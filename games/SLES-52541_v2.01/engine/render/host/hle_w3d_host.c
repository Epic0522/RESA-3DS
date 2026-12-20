/* hle_w3d_host.c - host back-end of the 3D world: a model of what the PSP GE does with
 * hle_w3d.c's draws, so the converter, the matrices, the strips / sub-lists, the guard-band classification and the CPU
 * clipper run (and are checked) on the host:
 *   - the sub-list of a cached mesh is executed like the GE does it (VTYPE, PRIM after PRIM with the vertex address
 *     advancing, RET); vertices: 16-bit UV / 32768 x texture scale + offset, 16-bit positions / 32768, world matrix,
 *     identity view, the projection; strip triangles with the GE's alternating winding;
 *   - the GE's discard rules are CHECKED (they must never trigger: the classification exists to avoid them): a vertex
 *     outside 0 <= x, y < 4096 after the viewport (centre 2048, 480 x 272), behind the near plane (the GE would clip),
 *     two vertices 0xAAAA (2730.625) or more apart in Y (a GE hardware restriction) - counted and reported;
 *   - with the host render capture on (--frames DIR) the triangles are rasterised into the same picture as the 2D
 *     (hle_raster.c: 16-bit Z like the GE, perspective-correct, fog, alpha test, blending, back-face culling).
 * Memory: the vertex cache is malloc'ed; the GE "epoch" advances after every atomic (the host has no GE latency).
 * Also modelled: the GE's near-plane clipping (w3d_gnear=1 sends triangles that cross the near plane; they are
 * clipped against Zc = -Wc, then the window rule applies to the clipped vertices), GE lighting with no light
 * sources (w3d_light=1: emissive + ambient light x vertex colour, alpha = vertex alpha x ambient alpha), directional
 * lights + normals and bone matrices for the lit / skinned pipelines (w3d_be_lights / w3d_be_bones). */
#ifndef HLE_PSP
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include "hle.h"
#include "hle_prof.h"
#ifdef HLE_3DS
#include <3ds.h>
#include "hle_gpu.h"
#include "sa_memory_budget.h"
#include "sa_world_matrix.h"
static unsigned lit_calls, skin_calls, indexed_refs, indexed_unique, gpu_skin_calls;
static uint64_t prepare_ticks, geometry_ticks, topology_ticks, checked_bytes;
static unsigned geometry_queries, geometry_misses;
static unsigned topology_hits, topology_misses, topology_long, topology_words, topology_evictions;
static unsigned topology_conflicts, topology_budget, topology_live_bytes;
static unsigned geometry_rebuild[3], geometry_reason[3];
static uint64_t geometry_rebuild_bytes;
void w3d_3ds_timing(void)
{
    static unsigned frames;
    if(!hle_pz_on || ++frames<10) return;
    LOG("PICA dynamic per frame: %u CPU model conversions (%u weighted), %u GPU skin vertices packed, indexed refs %u -> %u unique; dynamic lighting restored\n",
        lit_calls/10,skin_calls/10,gpu_skin_calls/10,indexed_refs/10,indexed_unique/10);
    LOG("PICA adapter per frame: matrix %.2f ms, geometry cache %.2f ms, primitive cache %.2f ms; geometry %u queries %u rebuilds, compared %llu KiB (instrumented spans)\n",
        (double)prepare_ticks*100.0/SYSCLOCK_ARM11,(double)geometry_ticks*100.0/SYSCLOCK_ARM11,
        (double)topology_ticks*100.0/SYSCLOCK_ARM11,geometry_queries/10,geometry_misses/10,
        (unsigned long long)(checked_bytes/10240));
    LOG("PICA geometry rebuilds per frame: world16 %u worldfloat %u lit %u; new/conflict %u key %u source %u; %llu KiB converted\n",
        geometry_rebuild[0]/10,geometry_rebuild[1]/10,geometry_rebuild[2]/10,
        geometry_reason[0]/10,geometry_reason[1]/10,geometry_reason[2]/10,
        (unsigned long long)(geometry_rebuild_bytes/10240));
    LOG("PICA topology per frame: %u hits %u misses %u long lists %u command words %u evictions\n",
        topology_hits/10,topology_misses/10,topology_long/10,topology_words/10,topology_evictions/10);
    LOG("PICA topology pressure: %u set-conflict %u budget evictions/frame, %u KiB live\n",
        topology_conflicts/10,topology_budget/10,topology_live_bytes/1024);
    topology_conflicts=topology_budget=0;
    topology_hits=topology_misses=topology_long=topology_words=topology_evictions=0;
    memset(geometry_rebuild,0,sizeof geometry_rebuild);
    memset(geometry_reason,0,sizeof geometry_reason); geometry_rebuild_bytes=0;
    prepare_ticks=geometry_ticks=topology_ticks=checked_bytes=0;
    geometry_queries=geometry_misses=0;
    frames=lit_calls=skin_calls=indexed_refs=indexed_unique=gpu_skin_calls=0;
}
#endif
#include "hle_render.h"
#include "hle_w3d.h"
#include "hle_w3d_me.h"

static W3dCam cam;
static float world[12];
static W3dState cur;
static int lighting_dirty = 1;
static uint32_t tex_raster;
static int tex_filter, tex_au, tex_av;
static uint32_t epoch = 1;
static uint64_t source_revision;
#ifdef HLE_3DS
static const uint8_t *tracked_arena;
static size_t tracked_arena_bytes;
static void static_mesh_invalidate(const void *p, size_t bytes);
#endif
static uint64_t n_tris, n_drawn, n_culled, n_out_window, n_behind, n_yspan, n_degenerate, n_atomics, n_meshes, n_cpu_tris, n_idx_tris, n_ranges;
static uint64_t n_nearclip, n_lit_verts;
static uint8_t *scratch;
static uint32_t scratch_n;
static int cur_path;                         /* diagnostics: 0 mesh, 1 range, 2 indexed, 3 CPU floats, 4 lit */
static void copies_free(void);
static const char *path_name[] = {"mesh", "range", "indexed", "cpu-float", "lit"};

void *w3d_plat_arena(uint32_t bytes)
{
    void *p=calloc(1, bytes);
#ifdef HLE_3DS
    tracked_arena=p; tracked_arena_bytes=p ? bytes : 0;
#endif
    return p;
}
void w3d_plat_flush(const void *p, uint32_t bytes)
{
    source_revision++;
#ifdef HLE_3DS
    static_mesh_invalidate(p,bytes);
#else
    (void)p; (void)bytes;
#endif
}
uint32_t w3d_plat_us(void)
{
#ifdef HLE_3DS
    return (uint32_t)(hle_host_seconds() * 1000000.0);
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u);
#endif
}

/* GE lighting without light sources (w3d_light): emissive + ambient light x vertex colour, alpha x ambient alpha */
static inline uint32_t mul255(uint32_t a, uint32_t b) { return (a * b + 127u) / 255u; }
static uint32_t light_c(uint32_t c)
{
    if (!cur.light) return c;
    uint32_t o = 0;
    for (int i = 0; i < 3; i++) {
        uint32_t v = (cur.lemis >> (8 * i) & 0xFF) + mul255(c >> (8 * i) & 0xFF, cur.lamb >> (8 * i) & 0xFF);
        o |= (v > 255 ? 255 : v) << (8 * i);
    }
    return o | mul255(c >> 24, cur.lamb >> 24) << 24;
}

int w3d_be_target(void)
{
    uint32_t fb = hle_render_cur_fb(), scr = hle_render_screen_raster();
    return !(scr && fb && fb != scr);        /* a mirror / render-target camera: not the screen */
}

int w3d_be_begin(const W3dCam *c)
{
    if (!w3d_defer_flushing && !w3d_be_target()) return 0;   /* (deferred records were checked when taken) */
    copies_free();
    cam = *c;
    n_atomics++;
    return 1;
}

uint32_t w3d_be_epoch(void) { return epoch; }
void w3d_be_end(void) {
    epoch++;
#ifdef HLE_3DS
    hle_gpu_kick();
#endif
}
void w3d_be_kick(void) {}
void w3d_be_world(const float m[12]) { memcpy(world, m, sizeof world); }

int w3d_be_texture(uint32_t raster, int filter, int au, int av, int *aclass)
{
    *aclass = 0;
    tex_raster = raster;
    tex_filter = filter;
    tex_au = au;
    tex_av = av;
    if (!raster) return 1;
    int a = hle_raster_alpha_class(raster);
    if (a < 0) return 0;
    *aclass = a;
    return 1;
}

void w3d_be_state(const W3dState *st)
{
    cur = *st;
    lighting_dirty = 1;
}

void *w3d_be_alloc(uint32_t bytes)
{
    if (bytes > scratch_n) {
        free(scratch);
        scratch = malloc(bytes);
        scratch_n = scratch ? bytes : 0;
    }
    return scratch;
}

/* the lit pipelines' projection, the game's lights and bone matrices */
static float proj_cur[16];
static int proj_custom;
static W3dLights lights_cur;
static float bones[8][12];
static int nbones_cur;

void w3d_be_proj(const float *p)
{
    if (p) { memcpy(proj_cur, p, sizeof proj_cur); proj_custom = 1; }
    else proj_custom = 0;
}
void w3d_be_lights(const W3dLights *l) { lights_cur = *l; lighting_dirty = 1; }
void w3d_be_bones(int n, const float (*m)[12])
{
    nbones_cur = n > 8 ? 8 : n;
    memcpy(bones, m, sizeof bones[0] * (size_t)nbones_cur);
}

/* GE model: object position -> clip (x, y, z, w) and the view-space z (fog) */
#ifdef HLE_3DS
static int object_vertices;
#endif
static void ge_xform(float x, float y, float z, float *clip, float *vz)
{
#ifdef HLE_3DS
    if (object_vertices) {
        clip[0]=x; clip[1]=y; clip[2]=z; clip[3]=1; *vz=0;
        return;
    }
#endif
    float p[3];
    for (int k = 0; k < 3; k++) p[k] = x * world[k] + y * world[3 + k] + z * world[6 + k] + world[9 + k];
    *vz = p[2];
    const float *m = proj_custom ? proj_cur : cam.proj;
    for (int k = 0; k < 4; k++) clip[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
}

/* a GE vertex of any type (weights / UV / normal / position; colour not used by the lit converter): the GE layout rule
   (every element aligned to its size, the vertex to its largest element; PPSSPP and the PSP agree) */
typedef struct { int nw, wsz, uvf, nf, pf; uint32_t woff, uvoff, noff, poff, size; } HLay;
static HLay hlay(uint32_t vt)
{
    static HLay cached;
    static uint32_t cached_type;
    static int valid;
    if(valid && cached_type==vt) return cached;
    static const int esz[4] = {0, 1, 2, 4};
    HLay l;
    memset(&l, 0, sizeof l);
    int wf = (int)(vt >> 9 & 3), tf = (int)(vt & 3), nf = (int)(vt >> 5 & 3), pf = (int)(vt >> 7 & 3);
    l.nw = wf ? (int)(vt >> 14 & 7) + 1 : 0;
    l.wsz = esz[wf]; l.uvf = tf; l.nf = nf; l.pf = pf;
    uint32_t o = 0, big = 1;
#define ALIGN(sz) do { uint32_t s_ = (uint32_t)(sz); if (s_ > big) big = s_; o = (o + s_ - 1) & ~(s_ - 1); } while (0)
    if (l.nw) { ALIGN(esz[wf]); l.woff = o; o += (uint32_t)(l.nw * esz[wf]); }
    if (tf) { ALIGN(esz[tf]); l.uvoff = o; o += 2u * (uint32_t)esz[tf]; }
    if (nf) { ALIGN(esz[nf]); l.noff = o; o += 3u * (uint32_t)esz[nf]; }
    if (pf) { ALIGN(esz[pf]); l.poff = o; o += 3u * (uint32_t)esz[pf]; }
#undef ALIGN
    l.size = (o + big - 1) & ~(big - 1);
    cached=l; cached_type=vt; valid=1;
    return l;
}

static float rd_comp(const uint8_t *p, int fmt, int i, int is_uv)
{
    switch (fmt) {
    case 1: return is_uv ? p[i] / 128.0f : ((const int8_t *)p)[i] / 127.0f;
    case 2: return is_uv ? ((const uint16_t *)p)[i] / 32768.0f : ((const int16_t *)p)[i] / 32768.0f;
    default: { float f; memcpy(&f, p + 4 * i, 4); return f; }
    }
}

/* the GE's lighting with the game's lights (state lights): colour = MAC x AC + sum(MDC x light x max(N.L, 0) / |N|) */
static uint32_t lit_colour(const float *nrm)
{
    static float ambient[3], diffuse[4][3];
    static int nlights;
    uint32_t m = cur.lamb, sa = cur.lemis & 0xFF, sd = cur.lemis >> 8 & 0xFF;
    if(lighting_dirty) {
        nlights=lights_cur.n < cur.lights-1 ? lights_cur.n : cur.lights-1;
        if(nlights<0) nlights=0;
        if(nlights>4) nlights=4;
        for(int ch=0;ch<3;++ch) {
            float mc=(float)(m>>(8*ch)&0xFF)/255.0f;
            ambient[ch]=(float)(cur.lemit>>(8*ch)&0xFF)/255.0f + mc*sa/255.0f*lights_cur.amb[ch];
            for(int i=0;i<nlights;++i) diffuse[i][ch]=mc*sd/255.0f*lights_cur.col[i][ch];
        }
        lighting_dirty=0;
    }
    float n_len = sqrtf(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
    float dots[4];
    for(int i=0;i<nlights;++i)
        dots[i]=n_len>0.0f ? (nrm[0]*lights_cur.dir[i][0]+nrm[1]*lights_cur.dir[i][1]+
                              nrm[2]*lights_cur.dir[i][2])/n_len : 0.0f;
    uint32_t o = 0;
    for (int ch = 0; ch < 3; ch++) {
        float v=ambient[ch];
        for(int i=0;i<nlights;++i) if(dots[i]>0.0f) v+=diffuse[i][ch]*dots[i];
        float c = v * 255.0f + 0.5f;
        o |= (uint32_t)(c <= 0.0f ? 0 : c >= 255.0f ? 255 : (int)c) << (8 * ch);
    }
    return o | (m & 0xFF000000u);
}

typedef struct { float clip[4], vz, u, v; uint32_t c; } GV;

static void tri_post(const GV *a, const GV *b, const GV *c)
{
    const GV *t[3] = {a, b, c};
    float xs[3], ys[3];
    for (int i = 0; i < 3; i++) {
        float w = t[i]->clip[3];
        if (!(w > 0.0f) || t[i]->clip[2] < -w * 1.0001f - 1e-6f) { n_behind++; return; }   /* not near-clipped */
        xs[i] = 2048.0f + t[i]->clip[0] / w * 240.0f;
        ys[i] = 2048.0f - t[i]->clip[1] / w * 136.0f;
        if (!(xs[i] >= 0.0f && xs[i] < 4096.0f && ys[i] >= 0.0f && ys[i] < 4096.0f)) {
            if (++n_out_window <= 8)
                LOG("world3d host GE model: window violation #%llu (%s): vertex %d clip %.3f %.3f %.3f %.3f -> screen "
                    "%.1f %.1f\n", (unsigned long long)n_out_window, path_name[cur_path], i, t[i]->clip[0],
                    t[i]->clip[1], t[i]->clip[2], w, xs[i], ys[i]);
            return;
        }
    }
    float ymin = fminf(ys[0], fminf(ys[1], ys[2])), ymax = fmaxf(ys[0], fmaxf(ys[1], ys[2]));
    if (ymax - ymin >= 2730.625f) { n_yspan++; return; }
    float area = (xs[1] - xs[0]) * (ys[2] - ys[0]) - (ys[1] - ys[0]) * (xs[2] - xs[0]);
    if (area == 0.0f) { n_degenerate++; return; }
    /* front faces: negative area on the y-down screen (= the GE's CCW, sceGuFrontFace(GU_CCW)) */
    int front = w3d_opt_front ? area > 0.0f : area < 0.0f;
    if ((cur.cull == 1 && !front) || (cur.cull == 2 && front)) { n_culled++; return; }
    n_drawn++;
    if (!hle_raster_is_open()) return;
    Rnd3Vtx v[3];
    float fog_end=cam.far_z, fog_start=cam.fog_z;
#ifdef HLE_3DS
    fog_end*=0.88f;fog_start=fminf(fog_start,cam.far_z*0.60f);
#endif
    float fog1 = -fog_end, fog2 = fog_end > fog_start ? -1.0f / (fog_end - fog_start) : 0.0f;
    for (int i = 0; i < 3; i++) {
        float w = t[i]->clip[3];
        v[i].x = t[i]->clip[0] / w;
        v[i].y = t[i]->clip[1] / w;
        float zn = t[i]->clip[2] / w;
        v[i].z = 32767.5f - 32767.5f * zn;
        v[i].q = 1.0f / w;
        v[i].u = t[i]->u;
        v[i].v = t[i]->v;
        uint32_t c = t[i]->c;
        v[i].r = (float)(c & 0xFF); v[i].g = (float)(c >> 8 & 0xFF); v[i].b = (float)(c >> 16 & 0xFF);
        v[i].a = (float)(c >> 24);
        float f = (t[i]->vz + fog1) * fog2;
        v[i].fog = cur.fog ? (f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f) : 1.0f;
    }
    Rnd3State rs;
    memset(&rs, 0, sizeof rs);
    rs.s.raster = cur.textured ? tex_raster : 0;
    rs.s.filter = tex_filter;
    rs.s.addr_u = tex_au;
    rs.s.addr_v = tex_av;
    rs.s.src_blend = cur.src_blend;
    rs.s.dst_blend = cur.dst_blend;
    rs.blend = cur.blend;
    rs.atest = cur.atest;
    rs.ztest = cur.ztest;                       /* (a Z write without Z test: the PSP back-end tests ALWAYS) */
    rs.zwrite = cur.zwrite;
    rs.fog_color = cur.fog_color;
    hle_raster_tris3d(v, 3, &rs);
}

static uint32_t lerp_c(uint32_t a, uint32_t b, float t)
{
    uint32_t o = 0;
    for (int i = 0; i < 4; i++) {
        float x = (float)(a >> (8 * i) & 0xFF), y = (float)(b >> (8 * i) & 0xFF), v = x + (y - x) * t + 0.5f;
        o |= (uint32_t)(v < 0.0f ? 0 : v > 255.0f ? 255 : (int)v) << (8 * i);
    }
    return o;
}

/* the GE: a triangle with every vertex outside the near clip surface (Zc < -Wc) is discarded, one that crosses it is
   clipped (clipped first, then divided) and the window rule applies to the result */
static void tri(const GV *a, const GV *b, const GV *c)
{
    const GV *t[3] = {a, b, c};
    n_tris++;
    float d[3];
    int nin = 0;
    for (int i = 0; i < 3; i++) { d[i] = t[i]->clip[2] + t[i]->clip[3]; nin += d[i] >= 0.0f; }
    if (nin == 3) { tri_post(a, b, c); return; }
    if (nin == 0) return;                       /* all outside one clipping surface: discarded */
    n_nearclip++;
    static int diag_nc = 6;                     /* a near-clipped triangle must lie inside the guard pyramid */
    for (int i = 0; i < 3 && diag_nc > 0; i++) {
        float w = t[i]->clip[3];
        if (!(w > 0.0f) || fabsf(t[i]->clip[0]) > 8.5f * w || fabsf(t[i]->clip[1]) > 10.0f * w) {
            diag_nc--;
            LOG("world3d host GE model: near-clipped triangle (%s) with a vertex outside the guard pyramid: "
                "%.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f\n", path_name[cur_path],
                a->clip[0], a->clip[1], a->clip[2], a->clip[3], b->clip[0], b->clip[1], b->clip[2], b->clip[3],
                c->clip[0], c->clip[1], c->clip[2], c->clip[3]);
            break;
        }
    }
    GV poly[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const GV *p = t[i], *q = t[(i + 1) % 3];
        float dp = d[i], dq = d[(i + 1) % 3];
        if (dp >= 0.0f) poly[n++] = *p;
        if ((dp >= 0.0f) != (dq >= 0.0f)) {
            float s = dp / (dp - dq);
            GV *r = &poly[n++];
            for (int k = 0; k < 4; k++) r->clip[k] = p->clip[k] + (q->clip[k] - p->clip[k]) * s;
            r->clip[2] = -r->clip[3];               /* on the near clip surface (no rounding drift) */
            r->vz = p->vz + (q->vz - p->vz) * s;
            r->u = p->u + (q->u - p->u) * s;
            r->v = p->v + (q->v - p->v) * s;
            r->c = lerp_c(p->c, q->c, s);
        }
    }
    for (int i = 1; i + 1 < n; i++) tri_post(&poly[0], &poly[i], &poly[i + 1]);
}

static void load(const W3dMeshView *m, const uint8_t *verts, uint32_t k, GV *o)
{
    int16_t x, y, z;
    if (m->fmt == W3D_FMT_LIT) {                 /* lit / skinned vertex (any vtype), GE skinning + lighting */
#ifdef HLE_3DS
        lit_calls++;
#endif
        HLay l = hlay(m->vtype);
        const uint8_t *v = verts + (size_t)k * l.size;
        float p[3], n[3] = {0, 0, 1};
        for (int i = 0; i < 3; i++) p[i] = rd_comp(v + l.poff, l.pf, i, 0);
        if (cur.lights && l.nf) for (int i = 0; i < 3; i++) n[i] = rd_comp(v + l.noff, l.nf, i, 0);
        o->u = l.uvf ? rd_comp(v + l.uvoff, l.uvf, 0, 1) * cur.uscale + cur.ubase : 0.0f;
        o->v = l.uvf ? rd_comp(v + l.uvoff, l.uvf, 1, 1) * cur.uscale + cur.vbase : 0.0f;
#ifdef HLE_3DS
        if(l.nw) skin_calls++;
#endif
        if (l.nw) {                               /* sum of weight x (vertex x bone matrix); weights not normalised */
            float ps[3] = {0, 0, 0}, ns[3] = {0, 0, 0};
            for (int b = 0; b < l.nw && b < nbones_cur; b++) {
                float w = l.wsz == 1 ? v[l.woff + (uint32_t)b] / 128.0f
                        : l.wsz == 2 ? ((const uint16_t *)(v + l.woff))[b] / 32768.0f
                        : rd_comp(v + l.woff, 3, b, 0);
                if (w == 0.0f) continue;
                const float *B = bones[b];
                for (int c = 0; c < 3; c++) {
                    ps[c] += w * (p[0] * B[c] + p[1] * B[3 + c] + p[2] * B[6 + c] + B[9 + c]);
                    if(cur.lights) ns[c] += w * (n[0] * B[c] + n[1] * B[3 + c] + n[2] * B[6 + c]);
                }
            }
            memcpy(p, ps, sizeof p);
            memcpy(n, ns, sizeof n);
        }
        float nw[3];                              /* the normal through the world matrix itself (GE) */
        if(cur.lights) for (int c = 0; c < 3; c++) nw[c] = n[0] * world[c] + n[1] * world[3 + c] + n[2] * world[6 + c];
#ifdef HLE_3DS
        o->c = cur.lights ? lit_colour(nw) : cur.lamb;
#else
        o->c = cur.lights ? lit_colour(nw) : 0xFFFFFFFFu;
#endif
        n_lit_verts++;
        ge_xform(p[0], p[1], p[2], o->clip, &o->vz);
        return;
    }
    if (m->fmt == W3D_FMT_UV16) {
        const W3dV16 *v = (const W3dV16 *)verts + k;
        x = v->x; y = v->y; z = v->z; o->c =
#ifdef HLE_3DS
            object_vertices ? v->c :
#endif
            light_c(v->c);
        o->u = v->u / 32768.0f * cur.uscale + cur.ubase;
        o->v = v->v / 32768.0f * cur.uscale + cur.vbase;
    } else {
        const W3dVF *v = (const W3dVF *)verts + k;
        x = v->x; y = v->y; z = v->z; o->c =
#ifdef HLE_3DS
            object_vertices ? v->c :
#endif
            light_c(v->c);
        o->u = v->u * cur.uscale + cur.ubase;
        o->v = v->v * cur.uscale + cur.vbase;
    }
    ge_xform(x / 32768.0f, y / 32768.0f, z / 32768.0f, o->clip, &o->vz);
}

#ifdef HLE_3DS
/* Match librw's mesh submission boundary: object-space vertices, one matrix
   upload per draw, and PICA clipping/perspective/culling. */
static RndGpuVtx mesh_vertices[4096];
static RndSkinVtx skin_mesh_vertices[4096];
static int skin_layout(const W3dMeshView *m,HLay *l)
{
    if(m->fmt!=W3D_FMT_LIT) return 0;
    *l=hlay(m->vtype);
    return !l->nw || (l->nw<=8 && l->wsz==1 && nbones_cur>=l->nw);
}
static void skin_pack(RndSkinVtx *o,const uint8_t *verts,unsigned k,const HLay *l)
{
    const uint8_t *v=verts+(size_t)k*l->size;
    for(int c=0;c<3;++c) o->p[c]=rd_comp(v+l->poff,l->pf,c,0);
    o->uv[0]=l->uvf ? rd_comp(v+l->uvoff,l->uvf,0,1)*cur.uscale+cur.ubase : 0;
    o->uv[1]=l->uvf ? rd_comp(v+l->uvoff,l->uvf,1,1)*cur.uscale+cur.vbase : 0;
    /* Material RGBA is live GPU state; fades must not duplicate/reconvert
     * an otherwise identical car or pedestrian vertex block. */
    o->color=0xffffffffu;
    for(int c=0;c<3;++c) o->normal[c]=l->nf ? rd_comp(v+l->noff,l->nf,c,0) : (c==2 ? 1.0f : 0.0f);
    memset(o->weights,0,sizeof o->weights);
    if(l->nw) memcpy(o->weights,v+l->woff,l->nw);
    else o->weights[0]=128;
    gpu_skin_calls++;
}
static void skin_vertex(unsigned out,const uint8_t *verts,unsigned k,const HLay *l)
{ skin_pack(&skin_mesh_vertices[out],verts,k,l); }
/* NULL selects the rigid-lit GPU entry, with no bone transform or upload. */
static const float (*mesh_bones(const W3dMeshView *m))[12]
{
    return hlay(m->vtype).nw ? bones : NULL;
}
static float matrix[16], fog[4];
static RndSkinLight gpu_lighting;
static Rnd3State gpu_state;
static int gpu_cull;
static void gpu_prepare(int lit)
{
    uint64_t started=hle_pz_on ? svcGetSystemTick() : 0;
    /* Static world materials use prelight plus shader mul/add, not the actor
       normal-light payload. Like GE state, retain that payload until an input
       actually changes; camera translation does not affect its normal basis. */
    if(lit) {
        static int valid, saved_count;
        static uint32_t saved_ambient, saved_surface, saved_emit;
        static float saved_basis[9];
        static W3dLights saved_lights;
        if(!valid || saved_count!=cur.lights || saved_ambient!=cur.lamb ||
           saved_surface!=cur.lemis || saved_emit!=cur.lemit ||
           memcmp(saved_basis,world,sizeof saved_basis) ||
           memcmp(&saved_lights,&lights_cur,sizeof saved_lights)) {
            memset(&gpu_lighting,0,sizeof gpu_lighting);
            int nl=cur.lights ? cur.lights-1 : 0;
            if(nl>lights_cur.n) nl=lights_cur.n;
            /* The fast-light shader consumes only the main directional. */
            if(nl>1) nl=1;
            for(int c=0;c<3;++c) {
                for(int k=0;k<3;++k) gpu_lighting.normal[c][k]=world[k*3+c];
                float mc=((cur.lamb>>(8*c))&255)/255.0f;
                gpu_lighting.ambient[c]=cur.lights ? ((cur.lemit>>(8*c))&255)/255.0f + mc*(cur.lemis&255)/255.0f*lights_cur.amb[c] : mc;
                for(int i=0;i<nl;++i) {
                    gpu_lighting.direction[i][c]=lights_cur.dir[i][c];
                    gpu_lighting.diffuse[i][c]=mc*((cur.lemis>>8)&255)/255.0f*lights_cur.col[i][c];
                }
            }
            saved_count=cur.lights; saved_ambient=cur.lamb;
            saved_surface=cur.lemis; saved_emit=cur.lemit;
            memcpy(saved_basis,world,sizeof saved_basis);
            saved_lights=lights_cur; valid=1;
        }
    }
    /* PSP keeps model/projection state across material draws. Reuse the
       composite only when every mathematical input is bit-identical. */
    static int prepared_valid, prepared_fog;
    static float prepared_world[12], prepared_proj[16], prepared_far, prepared_start;
    const float *p = proj_custom ? proj_cur : cam.proj;
    if(!prepared_valid || prepared_fog!=cur.fog || prepared_far!=cam.far_z ||
       prepared_start!=cam.fog_z || memcmp(prepared_world,world,sizeof world) ||
       memcmp(prepared_proj,p,sizeof prepared_proj)) {
    float clip[4][4];
    fog[0]=fog[1]=fog[2]=0; fog[3]=1;
    static SaWorldBasis world_basis;
    sa_world_clip(&world_basis,p,world,clip);
    for (int c=0; c<4; ++c) {
        matrix[c]=clip[1][c]; matrix[4+c]=-clip[0][c];
        matrix[8+c]=(clip[2][c]-clip[3][c])*0.5f; matrix[12+c]=clip[3][c];
    }
    if (cur.fog && cam.far_z > cam.fog_z) {
        /* These coefficients belong to the camera, not each building. Keep
         * exact arithmetic and refresh on either distance changing. */
        static int fog_coeff_valid;
        static float fog_far, fog_near, fog_end, inv;
        if(!fog_coeff_valid || fog_far!=cam.far_z || fog_near!=cam.fog_z) {
            fog_end=cam.far_z*0.88f;
            float fog_start=fminf(cam.fog_z,cam.far_z*0.60f);
            inv=1.0f/(fog_end-fog_start);
            fog_far=cam.far_z; fog_near=cam.fog_z; fog_coeff_valid=1;
        }
        fog[0]=-world[2]*inv; fog[1]=-world[5]*inv; fog[2]=-world[8]*inv;
        fog[3]=(fog_end-world[11])*inv;
    }
        memcpy(prepared_world,world,sizeof world); memcpy(prepared_proj,p,sizeof prepared_proj);
        prepared_fog=cur.fog; prepared_far=cam.far_z; prepared_start=cam.fog_z; prepared_valid=1;
    }
    Rnd3State s = {0};
    s.s.raster=cur.textured ? tex_raster : 0;
    s.s.filter=tex_filter; s.s.addr_u=tex_au; s.s.addr_v=tex_av;
    s.s.src_blend=cur.src_blend; s.s.dst_blend=cur.dst_blend;
    s.blend=cur.blend; s.atest=cur.atest; s.ztest=cur.ztest; s.zwrite=cur.zwrite; s.fog_color=cur.fog_color;
    int cull=cur.cull;
    if (w3d_opt_front && cull) cull=3-cull;
    gpu_state=s; gpu_cull=cull;
    if(hle_pz_on) prepare_ticks+=svcGetSystemTick()-started;
}
static void gpu_submit(int n, int strip)
{
    hle_raster_mesh3d(mesh_vertices,n,strip,&gpu_state,matrix,fog,gpu_cull,NULL,0,0);
}
static void gpu_pack_vertex(RndGpuVtx *v, const GV *g)
{
    memcpy(v->p,g->clip,sizeof v->p);
    v->uv[0]=g->u; v->uv[1]=g->v;
    v->color=g->c;
}
static void gpu_vertex(int i,const GV *g) { gpu_pack_vertex(&mesh_vertices[i],g); }
typedef struct StaticMesh {
    const uint8_t *source;
    uint8_t *copy;
    uint8_t *mirror;
    RndGpuVtx *vertices;
    RndCompactVtx *compact;
    RndUv16Vtx *uv16;
    RndSkinVtx *skin;
    uint32_t n, fmt, vtype, checked_epoch, stamp;
    uint64_t revision, gpu_epoch;
    size_t bytes, raw_bytes;
    int source_dirty, linear, mirrored, linked;
    struct StaticMesh *older, *newer;
    float uscale, ubase, vbase;
    int light;
    uint32_t lamb, lemis;
} StaticMesh;
/* Match the expanded3DS source cache: do not evict converted PICA vertices
 * merely because a fixed entry table fills before its byte budget. */
enum { STATIC_SETS=1024, STATIC_WAYS=8, STATIC_SLOTS=STATIC_SETS*STATIC_WAYS };
static StaticMesh static_meshes[STATIC_SLOTS];
static size_t static_mesh_bytes;
static size_t normal_mirror_bytes;
static uint32_t static_mesh_stamp;
static StaticMesh *cache_oldest,*cache_newest;
static unsigned cache_queries,cache_hits,cache_rebuilds,cache_budget_drops;
static uint64_t cache_uv16_saved;
static uint64_t cache_saved_copy_bytes;
enum { SOURCE_WRITES=64, SOURCE_PAGE=1024, SOURCE_PAGES=SA_SOURCE_CACHE_KIB };
static struct {uintptr_t address;size_t bytes;uint64_t revision;} source_writes[SOURCE_WRITES];
static uint64_t source_pages[SOURCE_PAGES];
static unsigned invalidation_checks,invalidation_overflows;
/* PSP flushes every successful conversion and in-place color rebake before
   drawing. Only that owned arena has this contract; temporary pointers still
   use exact byte checks per atomic. A reused block is flushed by its new owner. */
static int static_mesh_tracked(const uint8_t *p, size_t bytes)
{
    uintptr_t address=(uintptr_t)p, base=(uintptr_t)tracked_arena;
    return tracked_arena && address>=base && address-base<=tracked_arena_bytes &&
        bytes<=tracked_arena_bytes-(address-base);
}
static void static_mesh_invalidate(const void *p, size_t bytes)
{
    if(!bytes) return;
    /* The PSP conversion arena explicitly flushes each write. Journal those
     * ranges in O(1), instead of walking all 3072 PICA cache slots per write.
     * An entry older than the bounded history is conservatively rebuilt. */
    unsigned slot=(unsigned)(source_revision%SOURCE_WRITES);
    source_writes[slot].address=(uintptr_t)p;
    source_writes[slot].bytes=bytes;
    source_writes[slot].revision=source_revision;
    uintptr_t address=(uintptr_t)p,base=(uintptr_t)tracked_arena;
    if(tracked_arena && address>=base && address-base<tracked_arena_bytes){
        size_t off=address-base;
        if(bytes>tracked_arena_bytes-off)bytes=tracked_arena_bytes-off;
        size_t first=off/SOURCE_PAGE,last=(off+bytes-1)/SOURCE_PAGE;
        for(size_t i=first;i<=last && i<SOURCE_PAGES;++i)source_pages[i]=source_revision;
    }
}
static int static_mesh_changed(const StaticMesh *c)
{
    if(c->source_dirty)return 1;
    uint64_t elapsed=source_revision-c->revision;
    if(!elapsed)return 0;
    /* Page generations cheaply rule out unrelated writes even after the exact
     * journal wraps. Exact ranges below avoid rebuilding adjacent small meshes
     * that share a page when their recent writes are still in the journal. */
    size_t off=(uintptr_t)c->source-(uintptr_t)tracked_arena;
    size_t first=off/SOURCE_PAGE,last=(off+c->raw_bytes-1)/SOURCE_PAGE;
    if(last<SOURCE_PAGES){
        int changed=0;
        for(size_t i=first;i<=last;++i)if(source_pages[i]>c->revision){changed=1;break;}
        if(!changed)return 0;
    }
    if(elapsed>SOURCE_WRITES){++invalidation_overflows;return 1;}
    uintptr_t start=(uintptr_t)c->source;
    for(uint64_t v=source_revision;v>c->revision;--v){
        unsigned slot=(unsigned)(v%SOURCE_WRITES);
        ++invalidation_checks;
        if(source_writes[slot].revision!=v)return 1;
        uintptr_t address=source_writes[slot].address;
        if(address<=start ? start-address<source_writes[slot].bytes : address-start<c->raw_bytes)
            return 1;
    }
    return 0;
}
/* Retired in-flight blocks live until the existing GPU batch completes.
 * Bound this extra memory; ordinary evictions no longer force a drain each.
 * A full retirement queue retains the old synchronous safety fallback. */
enum { RETIRED_SLOTS=32, RETIRED_BUDGET=256*1024 };
static struct {void *p;size_t bytes;uint64_t epoch;} retired_meshes[RETIRED_SLOTS];
static size_t retired_bytes;
static unsigned deferred_releases, forced_releases;
static void static_mesh_collect(void)
{
    static uint64_t collected_epoch;
    if(!retired_bytes)return;
    uint64_t now=hle_gpu_geometry_epoch();
    if(now==collected_epoch)return;
    collected_epoch=now;
    for(unsigned i=0;i<RETIRED_SLOTS;++i)if(retired_meshes[i].p && retired_meshes[i].epoch!=now){
        linearFree(retired_meshes[i].p);retired_bytes-=retired_meshes[i].bytes;retired_meshes[i].p=NULL;
    }
}
/* Geometry vertices and topology share one existing bounded retirement queue.
 * Neither may be overwritten while the current command batch references it. */
static void geometry_release(void *p, size_t bytes, uint64_t used_epoch, int linear)
{
    if(!linear){free(p);return;}
    static_mesh_collect();
    if(used_epoch && used_epoch==hle_gpu_geometry_epoch()){
        if(bytes<=RETIRED_BUDGET-retired_bytes)
            for(unsigned i=0;i<RETIRED_SLOTS;++i)if(!retired_meshes[i].p){
                retired_meshes[i].p=p;retired_meshes[i].bytes=bytes;
                retired_meshes[i].epoch=used_epoch;retired_bytes+=bytes;++deferred_releases;return;
            }
        ++forced_releases;hle_gpu_geometry_wait(used_epoch);static_mesh_collect();
    }
    linearFree(p);
}
static void static_mesh_release(StaticMesh *c)
{
    geometry_release(c->copy,c->bytes,c->gpu_epoch,c->linear);
}
void w3d_3ds_cache_report(void)
{
    unsigned live=0,uv16_live=0;size_t redundant=0,uv16_saved=0;
    for(unsigned i=0;i<STATIC_SLOTS;++i)if(static_meshes[i].copy){
        ++live;if(!static_meshes[i].mirrored)redundant+=static_meshes[i].raw_bytes;
        if(static_meshes[i].uv16){++uv16_live;uv16_saved+=(size_t)static_meshes[i].n*4;}
    }
    LOG("3DS PICA mesh cache: %u/%u slots, %u KiB; interval %u queries %u hits %u rebuilds %u budget drops; %u KiB raw copies omitted, %llu KiB copies avoided\n",
        live,STATIC_SLOTS,(unsigned)(static_mesh_bytes/1024),cache_queries,cache_hits,cache_rebuilds,cache_budget_drops,
        (unsigned)(redundant/1024),(unsigned long long)(cache_saved_copy_bytes/1024));
    LOG("3DS mesh retirement: %u deferred, %u forced waits, %u KiB pending\n",
        deferred_releases,forced_releases,(unsigned)(retired_bytes/1024));
    LOG("3DS mesh writes: %u lazy range checks, %u expired histories\n",
        invalidation_checks,invalidation_overflows);
    LOG("3DS world UV16: %u resident meshes save %u KiB, %llu KiB expansion avoided this interval\n",
        uv16_live,(unsigned)(uv16_saved/1024),(unsigned long long)(cache_uv16_saved/1024));
    LOG("3DS CPU mesh mirrors: %u/%u KiB moved out of linear heap\n",
        (unsigned)(normal_mirror_bytes/1024),(unsigned)(SA_MESH_MIRROR_BYTES/1024));
    extern void hle_raster_alpha_report(void);
    hle_raster_alpha_report();
    invalidation_checks=invalidation_overflows=0;
    deferred_releases=forced_releases=0;
    cache_queries=cache_hits=cache_rebuilds=cache_budget_drops=0;cache_saved_copy_bytes=0;
    cache_uv16_saved=0;
}
/* Intrusive LRU: memory-pressure eviction no longer scans the entire entry table
 * for each discarded block during a drive through fresh scenery. */
static void static_mesh_unlink(StaticMesh *c)
{
    if(!c->linked)return;
    if(c->older)c->older->newer=c->newer;else cache_oldest=c->newer;
    if(c->newer)c->newer->older=c->older;else cache_newest=c->older;
    c->older=c->newer=NULL;c->linked=0;
}
static void static_mesh_touch(StaticMesh *c)
{
    if(cache_newest==c)return;
    static_mesh_unlink(c);c->older=cache_newest;
    if(cache_newest)cache_newest->newer=c;else cache_oldest=c;
    cache_newest=c;c->linked=1;
}
static void static_mesh_drop(StaticMesh *c)
{
    static_mesh_unlink(c);
    if(c->mirror){normal_mirror_bytes-=c->raw_bytes;free(c->mirror);}
    if(c->copy) {
        static_mesh_bytes-=c->bytes;
        static_mesh_release(c);
    }
    memset(c,0,sizeof *c);
}
static StaticMesh *static_mesh_impl(const W3dMeshView *m,const uint8_t *verts)
{
    static_mesh_collect();
    /* PSP reuses converted geometry directly. Cache only pre-skin vertices:
       matrices remain live per draw. Exact bytes detect arena reuse/rewrites. */
    if(!m->nverts || m->nverts>65536) return NULL;
    HLay sl; int skin=skin_layout(m,&sl);
    size_t stride=m->fmt==W3D_FMT_UV16 ? sizeof(W3dV16) : sizeof(W3dVF);
    if(m->fmt==W3D_FMT_LIT) {
        HLay l=hlay(m->vtype);
        if((cur.lights && !skin) || (l.nw && !skin)) return NULL;
        stride=l.size;
    }
    size_t raw=(size_t)m->nverts*stride;
    int tracked=static_mesh_tracked(verts,raw);
    /* Owned PSP conversion arena explicitly flushes each write. Its mirror
     * was wasting linear memory (and upload bandwidth) without ever being
     * read on ordinary hits. Untracked guest/temporary vertices still need
     * exact-byte validation and retain their mirror. */
    size_t aligned=tracked ? 0 : (raw+3)&~(size_t)3;
    ++cache_queries;
    int compact=m->fmt!=W3D_FMT_LIT;
    int uv16=m->fmt==W3D_FMT_UV16;
    size_t bytes=aligned+(size_t)m->nverts*(skin ? sizeof(RndSkinVtx) : uv16 ? sizeof(RndUv16Vtx) : compact ? sizeof(RndCompactVtx) : sizeof(RndGpuVtx));
    if(bytes>SA_PICA_MESH_BYTES) return NULL;
    uintptr_t key=(uintptr_t)verts;
    unsigned set=(((key>>4)^(key>>13)^(key>>22))%STATIC_SETS)*STATIC_WAYS;
    uint32_t vtype=m->fmt==W3D_FMT_LIT ? m->vtype : 0;
    /* Unlit world colors are baked into vertices; inactive material colors
       must not invalidate them. GPU lit material RGBA is live uniform state;
       CPU fallback vertices still contain the complete material RGBA. */
    int light=0; /* World material is GPU state, as on PSP. */
    uint32_t lamb=skin ? 0 :
        (m->fmt==W3D_FMT_LIT || light) ? cur.lamb : 0;
    uint32_t lemis=light ? cur.lemis : 0;
    StaticMesh *c=&static_meshes[set];
    int same=0, reason=0;
    for(unsigned i=0;i<STATIC_WAYS;++i) {
        StaticMesh *p=&static_meshes[set+i];
        if(p->copy && p->source==verts) reason=1;
        /* One source may be drawn with several materials. Search all ways
           for the full conversion key instead of overwriting its first variant. */
        if(p->copy && p->source==verts && p->n==m->nverts && p->fmt==m->fmt && p->vtype==vtype &&
           (uv16 || (p->uscale==cur.uscale && p->ubase==cur.ubase && p->vbase==cur.vbase)) &&
           p->light==light && p->lamb==lamb && p->lemis==lemis) {
            c=p; same=1; break;
        }
        if(!p->copy || (c->copy && p->stamp<c->stamp)) c=p;
    }
    if(same && tracked && static_mesh_changed(c)){same=0;reason=2;}
    if(same && !tracked && (c->checked_epoch!=epoch || c->revision!=source_revision)) {
        checked_bytes+=raw;
        same=memcmp(c->mirror ? c->mirror : c->copy,verts,raw)==0;
        if(!same)reason=2;
    }
    if(same)++cache_hits;
    if(!same) {
        uint8_t *mirror=NULL;
        geometry_misses++;++cache_rebuilds;
        if(hle_pz_on) {
            if(m->fmt<=W3D_FMT_LIT) geometry_rebuild[m->fmt]++;
            geometry_reason[reason]++; geometry_rebuild_bytes+=raw;
        }
        /* Retained linear vertices can still be referenced by submitted
           GPU work. Synchronize before either rewriting or recycling them. */
        if(c->linear && c->gpu_epoch && c->gpu_epoch==hle_gpu_geometry_epoch())
            static_mesh_drop(c); /* retain old storage, write into a fresh block */
        if(tracked && c->mirror){normal_mirror_bytes-=c->raw_bytes;free(c->mirror);c->mirror=NULL;}
        if(!tracked){
            /* Only CPU memcmp reads the raw mirror. Put up to4MiB on the
             * ordinary heap, retaining the old combined allocation fallback.
             * GPU vertices are separately owned and keep their existing fence. */
            static_mesh_drop(c);
            if(raw<=SA_MESH_MIRROR_BYTES-normal_mirror_bytes)mirror=malloc(raw);
            aligned=mirror ? 0 : (raw+3)&~(size_t)3;
            bytes=aligned+(size_t)m->nverts*(skin ? sizeof(RndSkinVtx) : uv16 ? sizeof(RndUv16Vtx) : compact ? sizeof(RndCompactVtx) : sizeof(RndGpuVtx));
        }
        if(!c->copy || c->bytes!=bytes) {
            static_mesh_drop(c);
            while(static_mesh_bytes+bytes>SA_PICA_MESH_BYTES) {
                StaticMesh *old=cache_oldest;
                if(!old){free(mirror);return NULL;}
                static_mesh_drop(old);++cache_budget_drops;
            }
            c->copy=linearAlloc(bytes);
            c->linear=c->copy!=NULL;
            if(!c->copy) c->copy=malloc(bytes);
            if(!c->copy){free(mirror);return NULL;}
            c->bytes=bytes; static_mesh_bytes+=bytes;
        }
        c->raw_bytes=raw;
        c->mirror=mirror;if(mirror)normal_mirror_bytes+=raw;
        c->skin=NULL; c->vertices=NULL; c->compact=NULL;c->uv16=NULL;
        if(skin) c->skin=(RndSkinVtx *)(c->copy+aligned);
        else if(uv16) c->uv16=(RndUv16Vtx *)(c->copy+aligned);
        else if(compact) c->compact=(RndCompactVtx *)(c->copy+aligned);
        else c->vertices=(RndGpuVtx *)(c->copy+aligned);
        c->mirrored=!tracked;
        if(!tracked)memcpy(c->mirror ? c->mirror : c->copy,verts,raw);
        else cache_saved_copy_bytes+=raw;
        c->source=verts; c->n=m->nverts; c->fmt=m->fmt; c->vtype=vtype;
        c->uscale=cur.uscale; c->ubase=cur.ubase; c->vbase=cur.vbase;
        c->light=light; c->lamb=lamb; c->lemis=lemis;
        if(skin) for(uint32_t i=0;i<m->nverts;++i) skin_pack(&c->skin[i],verts,i,&sl);
        else if(uv16) {
            for(uint32_t i=0;i<m->nverts;++i){
                const W3dV16 *src=(const W3dV16 *)verts+i;
                RndUv16Vtx *v=&c->uv16[i];
                v->p[0]=src->x;v->p[1]=src->y;v->p[2]=src->z;v->p[3]=1;
                /* GE UV16 is unsigned; PICA SHORT is signed. Recenter the
                 * full range and restore its bias in the draw uniform. */
                v->uv[0]=(int32_t)src->u-32768;v->uv[1]=(int32_t)src->v-32768;v->color=src->c;
            }
            cache_uv16_saved+=(size_t)m->nverts*(sizeof(RndCompactVtx)-sizeof(RndUv16Vtx));
        }
        else if(compact) for(uint32_t i=0;i<m->nverts;++i) {
            RndCompactVtx *v=&c->compact[i];
            if(m->fmt==W3D_FMT_UV16) {
                const W3dV16 *src=(const W3dV16 *)verts+i;
                v->p[0]=src->x; v->p[1]=src->y; v->p[2]=src->z; v->color=src->c;
                v->uv[0]=src->u/32768.0f*cur.uscale+cur.ubase;
                v->uv[1]=src->v/32768.0f*cur.uscale+cur.vbase;
            } else {
                const W3dVF *src=(const W3dVF *)verts+i;
                v->p[0]=src->x; v->p[1]=src->y; v->p[2]=src->z; v->color=src->c;
                v->uv[0]=src->u*cur.uscale+cur.ubase; v->uv[1]=src->v*cur.uscale+cur.vbase;
            }
            v->p[3]=1;
        }
        else for(uint32_t i=0;i<m->nverts;++i) { GV g; load(m,verts,i,&g); gpu_pack_vertex(&c->vertices[i],&g); }
        if(c->linear) GSPGPU_FlushDataCache(c->copy,c->bytes);
    }
    c->source_dirty=0;
    c->checked_epoch=epoch; c->revision=source_revision; c->stamp=++static_mesh_stamp;
    static_mesh_touch(c);
    return c;
}
static const RndGpuVtx *static_world_vertices(const StaticMesh *entry,unsigned first)
{
    gpu_state.compact=entry->uv16 ? 2 : entry->compact ? 1 : 0;
    gpu_state.compact_uv[0]=cur.uscale/32768.0f;
    gpu_state.compact_uv[1]=cur.ubase+cur.uscale;gpu_state.compact_uv[2]=cur.vbase+cur.uscale;
    if(entry->uv16)return (const RndGpuVtx *)(entry->uv16+first);
    if(entry->compact)return (const RndGpuVtx *)(entry->compact+first);
    return entry->vertices+first;
}
static StaticMesh *static_mesh(const W3dMeshView *m,const uint8_t *verts)
{
    if(!hle_pz_on) return static_mesh_impl(m,verts);
    uint64_t started=svcGetSystemTick();
    StaticMesh *result=static_mesh_impl(m,verts);
    geometry_ticks+=svcGetSystemTick()-started; geometry_queries++;
    return result;
}
static void gpu_mesh(const W3dMeshView *m, const uint8_t *verts, uint32_t first,
                     const uint16_t *idx, int n, int strip)
{
    /* Like librw's 3DS skin path, transform each referenced vertex once and
       retain indices. The GPU bridge copies this batch into its immutable
       frame arena before another atomic can reuse these scratch arrays. */
    static uint16_t remap[65536], mapped_indices[4096];
    static uint32_t seen[65536], generation;
    HLay sl; int gpu_skin=skin_layout(m,&sl);
    gpu_state.compact=0;
    gpu_state.world_material=m->fmt!=W3D_FMT_LIT && cur.light;
    gpu_state.material_mul=cur.lamb; gpu_state.material_add=cur.lemis & 0xFFFFFFu;
    object_vertices=1;
    StaticMesh *entry=static_mesh(m,verts);
    const RndGpuVtx *cached=entry ? entry->vertices : NULL;
    const RndSkinVtx *skin_cached=entry ? entry->skin : NULL;
    /* PSP draws indexed subsets from the same cached vertex block. Preserve
       the original indices on PICA too instead of remapping/copying vertices
       for every clipped subset and its repeated alpha pass. */
    if(idx && entry && entry->linear && n>0 && n<=4096*3 && n%3==0) {
        int valid=1;
        for(int i=0;i<n;++i) if(idx[i]>=m->nverts) { valid=0; break; }
        if(valid) {
            object_vertices=0;
            indexed_refs+=n; indexed_unique+=m->nverts;
            if(gpu_skin) hle_raster_skin3d(skin_cached,m->nverts,&gpu_state,matrix,fog,gpu_cull,
                idx,n,mesh_bones(m),hlay(m->vtype).nw,&gpu_lighting,1);
            else {
                hle_raster_mesh3d(static_world_vertices(entry,0),
                    m->nverts,0,&gpu_state,matrix,fog,gpu_cull,idx,n,1);
            }
            entry->gpu_epoch=hle_gpu_geometry_epoch();
            return;
        }
    }
    for(int off=0;off<n;) {
        int count=n-off, cap=strip ? 4096 : 4095;
        if(count>cap) count=cap;
        if(count<3) break;
        if(!strip) count-=count%3;
        if(idx) {
            if(++generation==0) { memset(seen,0,sizeof seen); generation=1; }
            unsigned unique=0;
            for(int i=0;i<count;++i) {
                uint16_t k=idx[off+i];
                if(seen[k]!=generation) {
                    seen[k]=generation; remap[k]=(uint16_t)unique;
                    if(skin_cached) skin_mesh_vertices[unique]=skin_cached[k];
                    else if(gpu_skin) skin_vertex(unique,verts,k,&sl);
                    else if(cached) mesh_vertices[unique]=cached[k];
                    else { GV g; load(m,verts,k,&g); gpu_vertex(unique,&g); }
                    ++unique;
                }
                mapped_indices[i]=remap[k];
            }
            indexed_refs+=count; indexed_unique+=unique;
            if(gpu_skin) hle_raster_skin3d(skin_mesh_vertices,unique,&gpu_state,matrix,fog,gpu_cull,mapped_indices,count,mesh_bones(m),hlay(m->vtype).nw,&gpu_lighting,0);
            else hle_raster_mesh3d(mesh_vertices,unique,0,&gpu_state,matrix,fog,gpu_cull,mapped_indices,count,0);
            off+=count;
            continue;
        }
        if(gpu_skin) {
            static uint16_t skin_indices[4096*3];
            unsigned ni=0;
            const RndSkinVtx *v=skin_cached ? skin_cached+first+off : skin_mesh_vertices;
            if(!skin_cached) for(int i=0;i<count;++i) skin_vertex(i,verts,first+off+i,&sl);
            if(strip) for(int i=0;i<count-2;++i) {
                skin_indices[ni++]=i+(i&1);skin_indices[ni++]=i+1-(i&1);skin_indices[ni++]=i+2;
            } else for(int i=0;i<count;++i) skin_indices[ni++]=i;
            hle_raster_skin3d(v,count,&gpu_state,matrix,fog,gpu_cull,skin_indices,ni,mesh_bones(m),hlay(m->vtype).nw,&gpu_lighting,skin_cached && entry->linear);
            if(skin_cached && entry->linear) entry->gpu_epoch=hle_gpu_geometry_epoch();
            if(off+count==n) break;
            off+=count-(strip ? 2 : 0);
            continue;
        }
        if(cached) {
            /* The bridge copies immediately into its immutable frame arena. */
            hle_raster_mesh3d(cached+first+off,count,strip,&gpu_state,matrix,fog,gpu_cull,NULL,0,0);
        } else {
            for(int i=0;i<count;++i) {
                GV g; load(m,verts,first+off+i,&g); gpu_vertex(i,&g);
            }
            gpu_submit(count,strip);
        }
        if(off+count==n) break;
        off+=count-(strip ? 2 : 0); /* even advance preserves strip winding */
    }
    object_vertices=0;
}
#endif
#ifdef HLE_3DS
/* PSP keeps primitive lists in cached display lists. Retain their expanded
   triangle indices too; exact command bytes detect reused guest allocations. */
typedef struct PrimitiveCache {
    const uint32_t *source;
    uint32_t *copy;
    uint16_t *indices;
    unsigned words, vertices, count, bytes, stamp;
    uint32_t hash;
    uint64_t gpu_epoch;
    int linear, linked;
    struct PrimitiveCache *older, *newer;
} PrimitiveCache;
enum { PRIMITIVE_SETS=128, PRIMITIVE_WAYS=8, PRIMITIVE_SLOTS=PRIMITIVE_SETS*PRIMITIVE_WAYS };
static PrimitiveCache primitive_cache[PRIMITIVE_SLOTS];
static unsigned primitive_bytes, primitive_stamp;
static PrimitiveCache *primitive_oldest, *primitive_newest;
/* Address lookup first, content hash on a miss. Exact bytes are still checked:
   guest allocations and cached slots may both be reused. */
typedef struct { const uint32_t *source; PrimitiveCache *entry; } PrimitiveRecent;
static PrimitiveRecent primitive_recent[256];
static void primitive_unlink(PrimitiveCache *p)
{
    if(!p->linked)return;
    if(p->older)p->older->newer=p->newer;else primitive_oldest=p->newer;
    if(p->newer)p->newer->older=p->older;else primitive_newest=p->older;
    p->older=p->newer=NULL;p->linked=0;
}
static void primitive_touch(PrimitiveCache *p)
{
    if(primitive_newest==p)return;
    primitive_unlink(p);p->older=primitive_newest;
    if(primitive_newest)primitive_newest->newer=p;else primitive_oldest=p;
    primitive_newest=p;p->linked=1;
}
static void primitive_drop(PrimitiveCache *p)
{
    primitive_unlink(p);
    if(p->copy) {
        if(hle_pz_on) ++topology_evictions;
        primitive_bytes-=p->bytes; topology_live_bytes=primitive_bytes;
        geometry_release(p->copy,p->bytes,p->gpu_epoch,p->linear);
    }
    memset(p,0,sizeof *p);
}
static const uint16_t *primitive_indices_impl(const uint32_t *words,unsigned n,
                                        unsigned *end_out,unsigned *count_out,int *linear_out,PrimitiveCache **owner_out)
{
    static uint16_t scratch[4096*3];
    static_mesh_collect();
    *linear_out=0; *owner_out=NULL;
    if(hle_pz_on) topology_words+=n;
    /* Expanded indices depend only on command bytes, not their guest address.
       Share identical lists across objects without sharing mutable vertices. */
    unsigned recent_key=(((uintptr_t)words>>4)^((uintptr_t)words>>12))&255;
    PrimitiveRecent *recent=&primitive_recent[recent_key];
    PrimitiveCache *direct=recent->entry;
    if(n<=256 && recent->source==words && direct && direct->copy && direct->words==n &&
       !memcmp(direct->copy,words,n*sizeof *words)) {
        if(hle_pz_on) ++topology_hits;
        direct->stamp=++primitive_stamp;primitive_touch(direct);
        *end_out=direct->vertices; *count_out=direct->count;
        *linear_out=direct->linear; *owner_out=direct; return direct->indices;
    }
    uint32_t hash=2166136261u;
    if(n<=256) for(unsigned i=0;i<n;++i) hash=(hash^words[i])*16777619u;
    unsigned set=((hash^(hash>>16))&(PRIMITIVE_SETS-1))*PRIMITIVE_WAYS;
    PrimitiveCache *slot=&primitive_cache[set];
    for(unsigned i=0;i<PRIMITIVE_WAYS;++i) {
        PrimitiveCache *p=&primitive_cache[set+i];
        if(n<=256 && p->copy && p->hash==hash && p->words==n &&
           !memcmp(p->copy,words,n*sizeof *words)) {
            if(hle_pz_on) ++topology_hits;
            recent->source=words; recent->entry=p;
            p->stamp=++primitive_stamp;primitive_touch(p);
            *end_out=p->vertices; *count_out=p->count; *linear_out=p->linear; *owner_out=p; return p->indices;
        }
        if(!p->copy || (slot->copy && p->stamp<slot->stamp)) slot=p;
    }
    if(hle_pz_on) { ++topology_misses; if(n>256) ++topology_long; }
    unsigned end=0,count=0;
    for(unsigned i=0;i<n;++i) {
        uint32_t w=words[i],cmd=w>>24;
        if(cmd==0x0B) break;
        if(cmd!=0x04) continue;
        unsigned cnt=w&0xffff,prim=(w>>16)&7;
        if(end+cnt>4096 || (prim!=3 && prim!=4)) return NULL;
        if(prim==3) for(unsigned j=0;j+2<cnt;j+=3) {
            scratch[count++]=end+j; scratch[count++]=end+j+1; scratch[count++]=end+j+2;
        } else for(unsigned j=0;j+2<cnt;++j) {
            scratch[count++]=end+j+(j&1); scratch[count++]=end+j+1-(j&1); scratch[count++]=end+j+2;
        }
        end+=cnt;
    }
    *end_out=end; *count_out=count;
    /* Unusually long lists retain the uncached path. */
    if(n>256) return scratch;
    unsigned bytes=n*sizeof *words+count*sizeof *scratch;
    if(!bytes) return scratch;
    if(hle_pz_on && slot->copy) ++topology_conflicts;
    primitive_drop(slot);
    while(primitive_bytes+bytes>SA_PICA_INDEX_BYTES) {
        PrimitiveCache *old=primitive_oldest;
        if(!old) return scratch;
        if(hle_pz_on) ++topology_budget;
        primitive_drop(old);
    }
    slot->copy=linearAlloc(bytes);
    slot->linear=slot->copy!=NULL;
    if(!slot->copy) slot->copy=malloc(bytes);
    if(!slot->copy) return scratch;
    slot->indices=(uint16_t *)(slot->copy+n);
    memcpy(slot->copy,words,n*sizeof *words);
    memcpy(slot->indices,scratch,count*sizeof *scratch);
    slot->source=words; slot->hash=hash; slot->words=n; slot->vertices=end; slot->count=count;
    slot->bytes=bytes; slot->stamp=++primitive_stamp; primitive_bytes+=bytes; topology_live_bytes=primitive_bytes;
    primitive_touch(slot);
    if(slot->linear) GSPGPU_FlushDataCache(slot->copy,bytes);
    recent->source=words; recent->entry=slot;
    *linear_out=slot->linear; *owner_out=slot;
    return slot->indices;
}
static const uint16_t *primitive_indices(const uint32_t *words,unsigned n,unsigned *end,unsigned *count,int *linear,PrimitiveCache **owner)
{
    if(!hle_pz_on) return primitive_indices_impl(words,n,end,count,linear,owner);
    uint64_t started=svcGetSystemTick();
    const uint16_t *result=primitive_indices_impl(words,n,end,count,linear,owner);
    topology_ticks+=svcGetSystemTick()-started;
    return result;
}
static int gpu_primitive_list(const W3dMeshView *m,const uint8_t *verts,uint32_t first,
                              const uint32_t *words,uint32_t n)
{
    unsigned end=0,nidx=0; int index_linear=0;
    PrimitiveCache *index_owner=NULL;
    const uint16_t *mesh_indices=primitive_indices(words,n,&end,&nidx,&index_linear,&index_owner);
    if(!mesh_indices) return 0;
    if(!nidx) return 1;
    HLay sl;
    gpu_state.compact=0;
    gpu_state.world_material=m->fmt!=W3D_FMT_LIT && cur.light;
    gpu_state.material_mul=cur.lamb; gpu_state.material_add=cur.lemis & 0xFFFFFFu;
    object_vertices=1;
    StaticMesh *entry=static_mesh(m,verts);
    if(skin_layout(m,&sl)) {
        const RndSkinVtx *v=entry ? entry->skin+first : skin_mesh_vertices;
        if(!entry) for(unsigned i=0;i<end;++i) skin_vertex(i,verts,first+i,&sl);
        object_vertices=0;
        hle_raster_skin3d(v,end,&gpu_state,matrix,fog,gpu_cull,mesh_indices,nidx,mesh_bones(m),hlay(m->vtype).nw,&gpu_lighting,entry && entry->linear ? (index_linear ? 3 : 1) : 0);
        /* Texture upload may complete an older batch inside the draw. */
        if(entry && entry->linear) {
            entry->gpu_epoch=hle_gpu_geometry_epoch();
            if(index_linear) index_owner->gpu_epoch=entry->gpu_epoch;
        }
        return 1;
    }
    if(entry && entry->linear && (entry->compact || entry->uv16)) {
        object_vertices=0;
        hle_raster_mesh3d(static_world_vertices(entry,first),end,0,&gpu_state,matrix,fog,gpu_cull,
            mesh_indices,nidx,index_linear ? 3 : 1);
        entry->gpu_epoch=hle_gpu_geometry_epoch();
        if(index_linear) index_owner->gpu_epoch=entry->gpu_epoch;
        return 1;
    }
    const RndGpuVtx *cached=entry ? entry->vertices : NULL;
    if(!cached) for(unsigned i=0;i<end;++i) { GV g;load(m,verts,first+i,&g);gpu_vertex(i,&g); }
    object_vertices=0;
    hle_raster_mesh3d(cached ? cached+first : mesh_vertices,end,0,&gpu_state,matrix,fog,gpu_cull,mesh_indices,nidx,cached && entry->linear ? (index_linear ? 3 : 1) : 0);
    /* Texture upload may complete an older batch inside the draw. */
    if(entry && entry->linear) {
        entry->gpu_epoch=hle_gpu_geometry_epoch();
        if(index_linear) index_owner->gpu_epoch=entry->gpu_epoch;
    }
    return 1;
}
#endif
static void run_prims(const W3dMeshView *m, const uint8_t *verts, uint32_t k, const uint32_t *words, uint32_t n)
{
    PZ_SCOPE(ge_draw);
#ifdef HLE_3DS
    gpu_prepare(m->fmt==W3D_FMT_LIT);
    if(gpu_primitive_list(m,verts,k,words,n)) return;
#endif
    for (uint32_t i = 0; i < n; i++) {
        uint32_t w = words[i], cmd = w >> 24;
        if (cmd == 0x0B) break;
        if (cmd != 0x04) continue;
        uint32_t cnt = w & 0xFFFF, prim = w >> 16 & 7;
#ifdef HLE_3DS
        if (prim == 3 || prim == 4) gpu_mesh(m,verts,k,NULL,cnt,prim==4);
        k+=cnt;
        continue;
#endif
        GV v[3];
        if (prim == 3) {
            for (uint32_t j = 0; j + 2 < cnt; j += 3) {
                for (int q = 0; q < 3; q++) load(m, verts, k + j + (uint32_t)q, &v[q]);
                tri(&v[0], &v[1], &v[2]);
            }
        } else if (prim == 4) {
            for (uint32_t j = 0; j < cnt; j++) {
                load(m, verts, k + j, &v[j % 3]);
                if (j < 2) continue;
                const GV *a = &v[(j - 2) % 3], *b = &v[(j - 1) % 3], *c = &v[j % 3];
                if ((j - 2) & 1) tri(b, a, c); else tri(a, b, c);
            }
        }
        k += cnt;                              /* the GE advances the vertex address after each PRIM */
    }
}

void w3d_be_mesh(const W3dMeshView *m, const uint8_t *override)
{
    n_meshes++;
    cur_path = 0;
    run_prims(m, override ? override : m->verts, 0, m->sub + 1, m->nsub - 1);   /* the sub-list: VTYPE, PRIM..., RET */
}

void w3d_be_range(const W3dMeshView *m, const uint8_t *override, uint32_t first_vert, const uint32_t *prims,
                  uint32_t nprims)
{
    n_ranges++;
    cur_path = 1;
    run_prims(m, override ? override : m->verts, first_vert, prims, nprims);
}

/* the host's "list memory" for the copies the second alpha pass draws again: kept until the next atomic */
static void *copies[256];
static int ncopies;
static const void *keep(const void *p, size_t bytes)
{
    if (ncopies >= 256) return NULL;
    void *c = malloc(bytes);
    if (c) { memcpy(c, p, bytes); copies[ncopies++] = c; }
    return c;
}
static void copies_free(void) { while (ncopies) free(copies[--ncopies]); }

static int in_again;
static void draw_indexed(const W3dMeshView *m, const uint8_t *override, const uint16_t *idx, int n)
{
    PZ_SCOPE(ge_draw);
    const uint8_t *verts = override ? override : m->verts;
#ifdef HLE_3DS
    gpu_prepare(m->fmt==W3D_FMT_LIT);
    gpu_mesh(m,verts,0,idx,n,0);
    return;
#endif
    cur_path = 2;
    for (int i = 0; i + 2 < n; i += 3) {
        GV g[3];
        for (int q = 0; q < 3; q++) load(m, verts, idx[i + q], &g[q]);
        static int diag_ix = 6;
        for (int q = 0; q < 3 && diag_ix > 0; q++)
            if (!(g[q].clip[3] > 0.0f) || fabsf(g[q].clip[0]) > 8.6f * g[q].clip[3]) {
                diag_ix--;
                LOG("world3d host GE model: indexed draw%s: triangle %d of %d, indices %u %u %u, vertex %d clip %.3f %.3f "
                    "%.3f %.3f, verts %p nverts %u\n", in_again ? " (again)" : "", i / 3, n / 3, idx[i], idx[i + 1],
                    idx[i + 2], q, g[q].clip[0], g[q].clip[1], g[q].clip[2], g[q].clip[3], (const void *)verts,
                    m->nverts);
                break;
            }
        n_idx_tris++;
        tri(&g[0], &g[1], &g[2]);
    }
}

static void draw_tris(const W3dVC *v, int n)
{
    PZ_SCOPE(ge_draw);
#ifdef HLE_3DS
    gpu_prepare(0);
    for(int off=0;off<n;) {
        int count=n-off; if(count>4095) count=4095; count-=count%3;
        if(!count) break;
        for(int i=0;i<count;++i) {
            const W3dVC *s=&v[off+i];
            GV g={{s->x,s->y,s->z,1},0,s->u*cur.uscale+cur.ubase,s->v*cur.uscale+cur.vbase,light_c(s->c)};
            gpu_vertex(i,&g);
        }
        gpu_submit(count,0); off+=count;
    }
    return;
#endif
    cur_path = 3;
    for (int i = 0; i + 2 < n; i += 3) {
        GV g[3];
        for (int q = 0; q < 3; q++) {
            const W3dVC *s = &v[i + q];
            g[q].u = s->u * cur.uscale + cur.ubase;
            g[q].v = s->v * cur.uscale + cur.vbase;
            g[q].c = light_c(s->c);
            ge_xform(s->x, s->y, s->z, g[q].clip, &g[q].vz);
        }
        n_cpu_tris++;
        tri(&g[0], &g[1], &g[2]);
    }
}

const void *w3d_be_indexed(const W3dMeshView *m, const uint8_t *override, const uint16_t *idx, int n)
{
    draw_indexed(m, override, idx, n);
    return keep(idx, (size_t)n * 2u);
}

const void *w3d_be_tris(const W3dVC *v, int n)
{
    draw_tris(v, n);
    return keep(v, (size_t)n * sizeof *v);
}

void w3d_be_prims(uint32_t vtype, const void *verts, int n)
{
    PZ_SCOPE(ge_draw);
    W3dMeshView mv;
    memset(&mv, 0, sizeof mv);
    mv.verts = verts;
    mv.fmt = W3D_FMT_LIT;
    mv.vtype = vtype;
#ifdef HLE_3DS
    gpu_prepare(1);
    gpu_mesh(&mv,verts,0,NULL,n,0);
    return;
#endif
    cur_path = 4;
    for (int i = 0; i + 2 < n; i += 3) {
        GV g[3];
        for (int q = 0; q < 3; q++) load(&mv, verts, (uint32_t)(i + q), &g[q]);
        n_cpu_tris++;
        tri(&g[0], &g[1], &g[2]);
    }
}

void w3d_be_indexed_again(const W3dMeshView *m, const uint8_t *override, const void *copy, int n)
{
    in_again = 1;
    if (copy) draw_indexed(m, override, copy, n);
    in_again = 0;
}

void w3d_be_tris_again(const void *copy, int n)
{
    if (copy) draw_tris(copy, n);
}

/* w3d_me: the host's ME writes operations (hle_w3d.c replays them through this back-end); a texture is
   its raster + the driver's filter / addressing, its alpha class the one w3d_be_texture reports */
int w3d_be_tex_desc(uint32_t raster, int filter, int au, int av, W3mTex *d)
{
    memset(d, 0, sizeof *d);
    d->textured = raster != 0;
    if (raster) {
        int a = hle_raster_alpha_class(raster);
        if (a < 0) return 0;
        d->acl = (uint32_t)a;
    }
    d->ok = 1;
    d->tbp = raster;
    d->psm_swz_exp = ((uint32_t)filter & 0xFF) | ((uint32_t)au & 0xFF) << 8 | ((uint32_t)av & 0xFF) << 16;
    return 1;
}
void w3d_be_hold(int on) { (void)on; }
void w3d_be_forget(void) {}
int w3d_be_seg(const uint32_t *seg) { (void)seg; return 1; }
int w3d_be_me_selftest(char *why, int why_n)
{
    snprintf(why, (size_t)why_n, "not needed on the host (operations, no GE words)");
    return 1;
}
const uint32_t *w3d_be_global_template(int *n) { *n = 0; return NULL; }

void w3d_be_report(void)
{
    LOG("world3d host GE model: %llu chunk ranges, %llu triangles near-clipped by the GE (w3d_gnear), %llu lit vertices\n",
        (unsigned long long)n_ranges, (unsigned long long)n_nearclip, (unsigned long long)n_lit_verts);
    LOG("world3d host GE model: %llu atomics, %llu cached meshes drawn, %llu indexed + %llu clipped CPU triangles; %llu "
        "triangles: %llu drawn, "
        "%llu culled (back faces), %llu degenerate; GE rule violations (must be 0): %llu outside the 4096 window, %llu "
        "behind the near plane, %llu Y span >= 2730.625\n", (unsigned long long)n_atomics, (unsigned long long)n_meshes,
        (unsigned long long)n_idx_tris, (unsigned long long)n_cpu_tris, (unsigned long long)n_tris, (unsigned long long)n_drawn,
        (unsigned long long)n_culled, (unsigned long long)n_degenerate, (unsigned long long)n_out_window,
        (unsigned long long)n_behind, (unsigned long long)n_yspan);
}
#endif
