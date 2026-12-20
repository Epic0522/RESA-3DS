#include "sa_startup_3ds.h"
/* PICA backend: PS2 texture decoding stays shared; rasterization runs on GPU. */
#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <string.h>
#include "hle.h"
#include "hle_prof.h"
#include "hle_hitch.h"
#include "hle_gpu.h"
#include "gpu_shader.h"
#include "sa_touch.h"
#include "sa_bottom_layout.h"
#include "sa_touch_art.h"
#include "sa_boot_3ds.h"
#include "sa_texture_filter.h"
#include "sa_texture_pack.h"
#include "sa_controls_3ds.h"
#include "sa_lowrider.h"
#include "sa_hud_3ds.h"
#include "sa_memory_budget.h"
#include "sa_world_uv.h"
#include "sa_reticle_pixels.h"
#include <malloc.h>

typedef RndGpuVtx Vertex;
_Static_assert(sizeof(Vertex)==28,"packed vertex stride");
_Static_assert(sizeof(RndUv16Vtx)==16,"PSP UV16 vertex stride");
/* PSP also submits RGBA8. Preserve byte-valued game colors exactly; clipper
   interpolants are rounded to the nearest byte before GPU interpolation. */
static uint32_t color_byte(float v)
{
    if(!(v>0)) return 0;
    if(v>=255) return 255;
    return (uint32_t)(v+0.5f);
}
static uint32_t pack_color(float r,float g,float b,float a)
{
    return color_byte(r) | (color_byte(g)<<8) | (color_byte(b)<<16) | (color_byte(a)<<24);
}
/* Cache-to-frame copies are disjoint. Block assignment lets the ARM compiler
   use LDM/STM instead of the libc loop's individual word transfers.
   This translation unit is built with -fno-strict-aliasing. */
static void copy_vertex_bytes(void *dst,const void *src,size_t bytes)
{
    typedef struct { uint32_t words[8]; } Block;
    if(((uintptr_t)dst|(uintptr_t)src)&3) { memcpy(dst,src,bytes); return; }
    Block *d=dst; const Block *s=src;
    while(bytes>=sizeof(Block)) { *d++=*s++; bytes-=sizeof(Block); }
    if(bytes) memcpy(d,s,bytes);
}
/* Independent halfword sums preserve the scalar uint16_t conversion even
 * on overflow. ARM11 UADD16 has no carry between the two index lanes. */
static inline uint32_t index_pair_add(uint32_t word,uint32_t bias)
{
#ifdef __arm__
    uint32_t result;
    __asm__("uadd16 %0, %1, %2" : "=r"(result) : "r"(word), "r"(bias) : "cc");
    return result;
#else
    return ((word+bias)&0xffffu) | (((word>>16)+(bias>>16))<<16);
#endif
}
static void copy_indices_base(uint16_t *dst,const uint16_t *src,unsigned count,unsigned base)
{
    if(!(((uintptr_t)dst|(uintptr_t)src)&3)) {
        uint32_t *d=(uint32_t*)dst;
        const uint32_t *s=(const uint32_t*)src;
        uint32_t bias=(base&0xffffu)*0x10001u;
        while(count>=8) {
            d[0]=index_pair_add(s[0],bias); d[1]=index_pair_add(s[1],bias);
            d[2]=index_pair_add(s[2],bias); d[3]=index_pair_add(s[3],bias);
            d+=4; s+=4; count-=8;
        }
        while(count>=2) { *d++=index_pair_add(*s++,bias); count-=2; }
        dst=(uint16_t*)d; src=(const uint16_t*)s;
    }
    while(count--) *dst++=(uint16_t)(base+*src++);
}
static int transform_loc, fogrow_loc, fogcolor_loc, uv_loc, skin_uv_loc;
static int skin_normal_loc, skin_ambient_loc, skin_direction_loc, skin_diffuse_loc;
static int skin_transform_loc, skin_fogrow_loc, skin_fogcolor_loc, bones_loc;
static shaderProgram_s skin_program, rigid_program, skin2_program, skin4_program;
static C3D_Tex fog_texture;
static uint32_t fog_stage_color;
static int fog_stage_valid;
static RndSkinVtx *skin_vertices;
static unsigned skin_used;
static float uniform_values[96][4];
static unsigned char uniform_valid[96];
static void set_uniform(int loc,float x,float y,float z,float w)
{
    float value[4]={x,y,z,w};
    if(uniform_valid[loc] && !memcmp(uniform_values[loc],value,sizeof value)) return;
    memcpy(uniform_values[loc],value,sizeof value); uniform_valid[loc]=1;
    C3D_FVUnifSet(GPU_VERTEX_SHADER,loc,x,y,z,w);
}
static void select_shader(int skin);
static int material_mul_loc, material_add_loc, input_scale_loc;
static void uniforms_for(const float *m, const float *fog, uint32_t color, int skin,const float *uv,const Rnd3State *material)
{
    if(!fog_stage_valid || fog_stage_color!=color) {
        C3D_TexEnvColor(C3D_GetTexEnv(5),color | 0xFF000000u);
        fog_stage_color=color; fog_stage_valid=1;
    }
    int compact=skin==3 || skin==4;
    select_shader(skin);
    if(compact) skin=0;
    if(!skin) {
        float scale=compact ? 1.0f/32768 : 1;
        set_uniform(input_scale_loc,scale,scale,scale,1);
        uint32_t mul=material && material->world_material ? material->material_mul : sa_device_white;
        uint32_t add=material && material->world_material ? material->material_add : 0;
        set_uniform(material_mul_loc,(mul&255)/255.0f,((mul>>8)&255)/255.0f,((mul>>16)&255)/255.0f,(mul>>24)/255.0f);
        set_uniform(material_add_loc,(add&255)/255.0f,((add>>8)&255)/255.0f,((add>>16)&255)/255.0f,0);
    }
    int tr=skin ? skin_transform_loc : transform_loc;
    int fr=skin ? skin_fogrow_loc : fogrow_loc;
    int fc=skin ? skin_fogcolor_loc : fogcolor_loc;
    static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    if (!m) m = identity;
    for (int i = 0; i < 4; ++i)
        set_uniform(tr+i, m[i*4], m[i*4+1], m[i*4+2], m[i*4+3]);
    set_uniform(fr, fog ? fog[0] : 0, fog ? fog[1] : 0,
                  fog ? fog[2] : 0, fog ? fog[3] : 0);
    set_uniform(fc, (color&255)/255.0f, ((color>>8)&255)/255.0f,
                  ((color>>16)&255)/255.0f, fog ? 0 : 1);
    set_uniform(skin ? skin_uv_loc : uv_loc,uv ? uv[0] : 1,uv ? uv[1] : 1,uv ? uv[2] : 0,uv ? uv[3] : 0);
}
static void uniforms(const float *m,const float *fog,uint32_t color) { uniforms_for(m,fog,color,0,NULL,NULL); }
typedef struct { C3D_Tex tex; uint32_t raster; unsigned stamp, bytes, levels; uint64_t used_epoch; } Texture;
static C3D_RenderTarget *target, *bottom_target;
static int on_bottom, bottom_cleared, frame_world, pixel_font;
void hle_gpu_pixel_font(int enabled){pixel_font=enabled;}
/* Map logical PAL HUD coordinates (640x448) to bottom-screen pixels. */
static float bottom_sx=1, bottom_sy=1, bottom_tx, bottom_ty;
static shaderProgram_s program;
static DVLB_s *shader;
static int selected_shader=-1;
static shaderProgram_s *program_for(int kind)
{
    return kind==5 ? &skin2_program : kind==6 ? &skin4_program :
           kind==2 ? &rigid_program : kind==1 ? &skin_program : &program;
}
static void select_shader(int skin)
{
    if(selected_shader==skin) return;
    shaderProgram_s *next=program_for(skin);
    shaderProgram_s *previous=selected_shader<0 ? NULL : program_for(selected_shader);
    int same_attributes=(selected_shader==1 || selected_shader==2 || selected_shader>=5) &&
                        (skin==1 || skin==2 || skin>=5);
    selected_shader=skin;
    /* Float and short world vertices share a program. A format change needs
       new attributes and inputscale, not a shader bind/constant reload. */
    if(previous!=next) {
        /* Uniform cache tracks physical registers across actual switches. */
        for(unsigned i=0;i<next->vertexShader->numFloat24Uniforms;++i) {
            unsigned id=next->vertexShader->float24Uniforms[i].id;
            if(id<96) uniform_valid[id]=0;
        }
        C3D_BindProgram(next);
    }
    if(same_attributes) return;
    C3D_AttrInfo *ai=C3D_GetAttrInfo(); AttrInfo_Init(ai);
    AttrInfo_AddLoader(ai,0,(skin==3 || skin==4) ? GPU_SHORT : GPU_FLOAT,(skin==1 || skin==2 || skin>=5) ? 3 : 4);
    AttrInfo_AddLoader(ai,1,skin==4 ? GPU_SHORT : GPU_FLOAT,2);
    AttrInfo_AddLoader(ai,2,GPU_UNSIGNED_BYTE,4);
    if(skin==1 || skin==2 || skin>=5) { AttrInfo_AddLoader(ai,3,GPU_UNSIGNED_BYTE,4); AttrInfo_AddLoader(ai,4,GPU_UNSIGNED_BYTE,4); AttrInfo_AddLoader(ai,5,GPU_FLOAT,3); }
}
static Vertex *vertices;
static uint16_t *indices, *pending_indices;
static unsigned index_used, pending_index_count;
static unsigned used, stamp, texbytes;
static unsigned flushed_used,flushed_skin,flushed_indices;
static unsigned early_submits,early_last_draw;
static uint64_t early_total,early_join_us,begin_wait_us,drain_wait_us;
static uint64_t async_frames;
static int active;
static int gpu_ready;
static int texenv_mode=-1;
static Texture *bound_texture;
static int bound_filter, bound_u, bound_v, bound_mip;
static int effect_valid, cached_src, cached_dst, cached_atest, cached_ztest, cached_zwrite;
static int cached_cull=-1;
static void cull_face(GPU_CULLMODE mode)
{
    if(cached_cull==(int)mode) return;
    C3D_CullFace(mode); cached_cull=mode;
}
static int bound_arena=-1;
static const void *bound_vertices;
static unsigned bound_vertex_stride,bound_vertex_attributes;
static void bind_vertices(const void *source,unsigned stride,unsigned attributes)
{
    if(bound_vertices==source&&bound_vertex_stride==stride&&bound_vertex_attributes==attributes)return;
    C3D_BufInfo *bi=C3D_GetBufInfo();BufInfo_Init(bi);
    BufInfo_Add(bi,source,stride,attributes,attributes==6?0x543210:0x210);
    bound_vertices=source;bound_vertex_stride=stride;bound_vertex_attributes=attributes;
}
static void bind_arena(int skin)
{
    if(bound_arena==skin) return;
    bind_vertices(skin ? (void *)skin_vertices : (void *)vertices,
        skin ? sizeof *skin_vertices : sizeof *vertices,skin ? 6 : 3);
    bound_arena=skin;
}
#define TEXTURES 512u
static Texture textures[TEXTURES];
/* Slot links use index + 1 so zero-initialized buckets are empty. */
static uint16_t texture_heads[256], texture_next[TEXTURES];
static unsigned texture_bucket(uint32_t raster)
{ return ((raster>>4)^(raster>>12)^(raster>>20))&255; }
static Texture *find_texture(uint32_t raster)
{
    if(!raster) return NULL;
    for(unsigned link=texture_heads[texture_bucket(raster)];link;link=texture_next[link-1])
        if(textures[link-1].raster==raster) return &textures[link-1];
    return NULL;
}
int hle_gpu_texture_resident(uint32_t raster,int mipmapped)
{
    int w,h;hle_raster_button_art(raster,&raster,&w,&h);
    Texture *t=find_texture(raster);
    return t && (!mipmapped || t->levels || !C3D_TexCalcMaxLevel(t->tex.width,t->tex.height));
}
static void link_texture(Texture *t)
{
    unsigned i=(unsigned)(t-textures), bucket=texture_bucket(t->raster);
    texture_next[i]=texture_heads[bucket]; texture_heads[bucket]=(uint16_t)(i+1);
}
static void unlink_texture(Texture *t)
{
    unsigned i=(unsigned)(t-textures);
    uint16_t *link=&texture_heads[texture_bucket(t->raster)];
    while(*link && *link!=i+1) link=&texture_next[*link-1];
    if(*link) *link=texture_next[i];
    texture_next[i]=0;
}
static unsigned texture_budget;

static Texture *last_texture;
static Vertex *pending_vertices;
static unsigned pending_count;
static Rnd3State pending_state;
static Texture *pending_texture;
static int pending_object, pending_cull;
static float pending_matrix[16], pending_fog[4];
static float pending_us, pending_vs;
static void flush3(void);
static void flush_buffers(void)
{
    /* Flush each append-only prefix once. Published cache lines remain
       immutable until the complete batch has finished. */
    if(used>flushed_used) GSPGPU_FlushDataCache(vertices+flushed_used,(used-flushed_used)*sizeof *vertices);
    if(skin_used>flushed_skin) GSPGPU_FlushDataCache(skin_vertices+flushed_skin,(skin_used-flushed_skin)*sizeof *skin_vertices);
    if(index_used>flushed_indices) GSPGPU_FlushDataCache(indices+flushed_indices,(index_used-flushed_indices)*sizeof *indices);
    flushed_used=used;flushed_skin=skin_used;flushed_indices=index_used;
}
static unsigned stat_draws, stat_vertices, stat_uploads, stat_bytes, stat_drains, stat_frames;
static uint64_t stat_upload_ticks, stat_wait_ticks, stat_submit_ticks;
static uint64_t stat_copy_ticks, stat_command_ticks;
static uint64_t stat_vertex_copy_ticks, stat_index_ticks, stat_vertex_bytes, stat_index_bytes;
#define VERTICES 65536u
#define INDICES (VERTICES * 3u)
#define TEX_BUDGET (32u * 1024u * 1024u)

extern void hle_c3d_buffer_reset(void);
extern void hle_c3d_draw_sample(uint64_t *,uint64_t *,unsigned *);
extern void hle_c3d_context_parts(uint64_t [7]);
extern void hle_c3d_run_queue(void);
extern void hle_c3d_frame_end_async(uint8_t);

/* Publish only append-only prefixes. Pad each arena to a fresh64-byte cache
 * line so future CPU writes cannot share a line with submitted data. */
static void pad_publish_arenas(void)
{
    unsigned end=(used+15u)&~15u;
    if(end>used)memset(vertices+used,0,(end-used)*sizeof *vertices);
    used=end;
    end=(skin_used+15u)&~15u;
    if(end>skin_used)memset(skin_vertices+skin_used,0,(end-skin_used)*sizeof *skin_vertices);
    skin_used=end;
    end=(index_used+31u)&~31u;
    if(end>index_used)memset(indices+index_used,0,(end-index_used)*sizeof *indices);
    index_used=end;
}
/* At most4 partial command lists plus the final list and the original clears
 * and two LCD transfers: remain well below Citro3D's32-entry queue. */
void hle_gpu_kick(void)
{
    if(!active || !frame_world || on_bottom || early_submits>=4 ||
       stat_draws-early_last_draw<128 || gpuCmdBufOffset+32>=gpuCmdBufSize)return;
    flush3();
    pad_publish_arenas();
    flush_buffers();
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    hle_c3d_run_queue();
    early_last_draw=stat_draws;++early_submits;++early_total;
    /* Do not advance geometry_epoch: every retained resource is still owned
     * by this frame, even if its first partial list has already completed. */
}
static uint64_t finish_early(void)
{
    if(!early_submits)return 0;
    uint64_t start=hle_hitch_now_us();
    /* Stock FrameEnd enqueues display transfers before setting swap flags.
     * An active mid-frame queue could finish them too early. Join AND stop/
     * clear it first; the final tail and LCD transfers then use stock order. */
    C3D_FrameWaitDone();
    early_submits=0;
    uint64_t elapsed=hle_hitch_now_us()-start;early_join_us+=elapsed;
    return elapsed;
}
void hle_gpu_pressure_dump(FILE*f)
{
    fprintf(f,"gpu_pipeline early_lists=%llu early_join_us=%llu begin_wait_us=%llu drain_us=%llu async_frames=%llu\n",
        (unsigned long long)early_total,(unsigned long long)early_join_us,
        (unsigned long long)begin_wait_us,(unsigned long long)drain_wait_us,(unsigned long long)async_frames);
}
static uint64_t geometry_epoch = 1;
uint64_t hle_gpu_geometry_epoch(void) { return geometry_epoch; }
static void begin(void)
{
    if (active) return;
    /* Guest pacing owns frame timing; a batch rollover must not wait VBlank. */
    uint64_t wait_began=hle_hitch_now_us();
    if (!C3D_FrameBegin(0)) hle_plat_exit(4);
    uint64_t waited=hle_hitch_now_us()-wait_began;
    hle_hitch_us[HITCH_GESYNC]+=waited;begin_wait_us+=waited;
    /* Blocking FrameBegin has completed the preceding queue. */
    ++geometry_epoch;
    /* A command-buffer batch is not a guest frame. Keep partial batches off
       the LCD; only the guest flip may attach this target for presentation. */
    C3D_RenderTargetSetOutput(NULL, GFX_TOP, GFX_LEFT, 0);
    C3D_RenderTargetSetOutput(NULL, GFX_BOTTOM, GFX_LEFT, 0);
    active = 1; used = 0; index_used = 0; skin_used = 0;
    flushed_used=flushed_skin=flushed_indices=early_submits=0;
    early_last_draw=stat_draws;
    selected_shader=-1;
    memset(uniform_valid,0,sizeof uniform_valid);
    texenv_mode=-1;
    bound_texture=NULL; effect_valid=0; cached_cull=-1;
    bound_arena=-1;
    bound_vertices=NULL;
    hle_c3d_buffer_reset();
    fog_stage_valid=0;
    C3D_TexBind(2,&fog_texture);
    C3D_TexEnv *fog_env=C3D_GetTexEnv(5);
    C3D_TexEnvInit(fog_env);
    C3D_TexEnvSrc(fog_env,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_TEXTURE2);
    C3D_TexEnvOpRgb(fog_env,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_ALPHA);
    C3D_TexEnvFunc(fog_env,C3D_RGB,GPU_INTERPOLATE);
    C3D_FrameDrawOn(on_bottom ? bottom_target : target);
    C3D_BindProgram(&program);
    cull_face(GPU_CULL_NONE);
    C3D_DepthMap(true, -1.0f, 0.0f);
}
static void drain(void)
{
    PZ_SCOPE(ge_flip);
    uint64_t start = hle_pz_on ? svcGetSystemTick() : 0;
    uint64_t hitch_start=hle_hitch_now_us();
    stat_drains++;
    flush3();
    if (active) { finish_early();flush_buffers(); C3D_FrameEnd(GX_CMDLIST_FLUSH); active = 0; }
    C3D_FrameWaitDone();
    ++geometry_epoch;
    if(hle_pz_on) stat_wait_ticks += svcGetSystemTick()-start;
    uint64_t elapsed=hle_hitch_now_us()-hitch_start;
    hle_hitch_us[HITCH_GESYNC]+=elapsed;drain_wait_us+=elapsed;
}
void hle_gpu_geometry_wait(uint64_t last_used)
{
    if(last_used && last_used == geometry_epoch) drain();
}

static unsigned morton(unsigned x, unsigned y)
{
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2)
         | ((x & 4) << 2) | ((y & 4) << 3);
}
static void remove_tex(Texture *t)
{
    if (!t->raster) return;
    unlink_texture(t);
    if(bound_texture==t) bound_texture=NULL;
    if(last_texture==t) last_texture=NULL;
    texbytes -= t->bytes;
    C3D_TexDelete(&t->tex);
    memset(t, 0, sizeof *t);
}
void hle_gpu_forget(uint32_t raster)
{
    int w,h;hle_raster_button_art(raster,&raster,&w,&h);
    Texture *t=find_texture(raster);
    if(t) { if(pending_count&&pending_texture==t)drain();else hle_gpu_geometry_wait(t->used_epoch); remove_tex(t); }
}
static Texture *texture(uint32_t raster, const uint8_t *rgba, int w, int h,int mipmapped)
{
    if (!raster) return NULL;
    const uint8_t *buttons=hle_raster_button_art(raster,&raster,&w,&h);
    if(buttons)rgba=buttons;
    Texture *found=last_texture && last_texture->raster==raster ? last_texture : find_texture(raster);
    /* Allocate levels only when sampled. HUD/menu atlases and non-mipmapped
     * world materials used to reserve and generate a full unused mip chain.
     * A later mipmapped use upgrades safely through the normal GPU fence. */
    if(found && mipmapped && !found->levels && C3D_TexCalcMaxLevel(found->tex.width,found->tex.height)){
        if(!rgba)hle_die(NULL,"missing pixels for mip upgrade: %08lx",(unsigned long)raster);
        hle_gpu_forget(raster);found=NULL;
    }
    if(found) { found->stamp=++stamp; found->used_epoch=geometry_epoch; return last_texture=found; }
    if(!rgba)return NULL;
    uint64_t hitch_start=hle_hitch_now_us(),sync_start=hle_hitch_us[HITCH_GESYNC];
    uint64_t upload_start = hle_pz_on ? svcGetSystemTick() : 0;
    unsigned tw = 8, th = 8;
    while (tw < (unsigned)w) tw <<= 1;
    while (th < (unsigned)h) th <<= 1;
    if (tw > 1024 || th > 1024) hle_die(NULL, "texture exceeds PICA limit: %dx%d", w, h);
    SaTexFormat fmt=sa_tex_format(rgba,(size_t)w*h);
    const GPU_TEXCOLOR formats[]={GPU_RGBA8,GPU_RGB8,GPU_LA8,GPU_A8};
    unsigned bpp=sa_tex_bpp(fmt);
    unsigned levels=mipmapped ? C3D_TexCalcMaxLevel(tw,th) : 0;
    unsigned size = C3D_TexCalcTotalSize(tw * th * bpp,levels);
    Texture *slot = NULL;
    while (!slot || texbytes + size > texture_budget) {
        Texture *old = NULL; slot = NULL;
        for (unsigned i = 0; i < TEXTURES; ++i) {
            if (!textures[i].raster) slot = &textures[i];
            else if (!old || textures[i].stamp < old->stamp) old = &textures[i];
        }
        if (slot && texbytes + size <= texture_budget) break;
        if (!old) hle_die(NULL, "GPU texture cache exhausted");
        if(pending_count&&pending_texture==old)drain();else hle_gpu_geometry_wait(old->used_epoch); remove_tex(old);
    }
    unsigned evicted=0;
    C3D_TexInitParams allocation={tw,th,levels,formats[fmt],GPU_TEX_2D,false};
    if(!C3D_TexInitWithParams(&slot->tex,NULL,allocation)){
        drain();
        do {
            Texture *old=NULL;
            for(unsigned i=0;i<TEXTURES;i++)if(textures[i].raster&&(!old||textures[i].stamp<old->stamp))old=&textures[i];
            if(!old)hle_die(NULL,"GPU texture allocation failed: %u bytes",size);
            remove_tex(old);++evicted;
        }while(!C3D_TexInitWithParams(&slot->tex,NULL,allocation));
        LOG("PICA contiguous allocation: %u evictions for %u KiB\n",evicted,size/1024);
    }
    uint8_t *out = slot->tex.data;
    /* Expand edge pixels into POT padding; RGBA8 is byte ordered ABGR on PICA. */
    sa_tex_upload_level(out,rgba,(unsigned)w,(unsigned)h,tw,th,fmt);
    /* PSP-generated mip levels use point decimation, preserving alpha values.
       Stored PS2 mip levels are not exposed by this RGBA bridge yet. */
    for(unsigned level=1;level<=levels;++level) {
        unsigned mw=tw>>level, mh=th>>level, pw=mw*2;
        const uint8_t *prev=C3D_Tex2DGetImagePtr(&slot->tex,level-1,NULL);
        uint8_t *next=C3D_Tex2DGetImagePtr(&slot->tex,level,NULL);
        for(unsigned y=0;y<mh;++y) for(unsigned x=0;x<mw;++x) {
            unsigned sx=x*2,sy=y*2;
            memcpy(next+bpp*(((y>>3)*(mw>>3)+(x>>3))*64+morton(x,y)),
                   prev+bpp*(((sy>>3)*(pw>>3)+(sx>>3))*64+morton(sx,sy)),bpp);
        }
    }
    slot->levels=levels; slot->bytes=size;
    C3D_TexSetFilterMipmap(&slot->tex,GPU_NEAREST);
    C3D_TexFlush(&slot->tex);
    slot->raster = raster; slot->stamp = ++stamp; slot->used_epoch=geometry_epoch; texbytes += size;
    link_texture(slot);
    stat_uploads++; stat_bytes += size;
    extern void hle_raster_gpu_uploaded(void);
    hle_raster_gpu_uploaded();
    if(hle_pz_on) stat_upload_ticks += svcGetSystemTick()-upload_start;
    uint64_t elapsed=hle_hitch_now_us()-hitch_start,sync=hle_hitch_us[HITCH_GESYNC]-sync_start;
    hle_hitch_us[HITCH_TEXCONV]+=elapsed>sync?elapsed-sync:0;
    if(elapsed>=100000)LOG("Slow PICA upload: %dx%d, %u KiB, %llu ms (%llu ms GPU wait)\n",w,h,size/1024,(unsigned long long)(elapsed/1000),(unsigned long long)(sync/1000));
    return last_texture = slot;
}
static GPU_BLENDFACTOR blend(int x)
{
    static const GPU_BLENDFACTOR factors[] = {GPU_ONE, GPU_ZERO, GPU_ONE,
        GPU_SRC_COLOR, GPU_ONE_MINUS_SRC_COLOR, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
        GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA, GPU_DST_COLOR, GPU_ONE_MINUS_DST_COLOR,
        GPU_SRC_ALPHA_SATURATE};
    return x >= 0 && x <= 11 ? factors[x] : GPU_ONE;
}
static GPU_TEXTURE_WRAP_PARAM wrap(int x)
{ return x == 2 ? GPU_MIRRORED_REPEAT : x == 3 || x == 4 ? GPU_CLAMP_TO_EDGE : GPU_REPEAT; }
static Vertex *reserve(unsigned n)
{
    if (n > VERTICES) hle_die(NULL, "draw too large: %u", n);
    if (used + n > VERTICES || (active && gpuCmdBufOffset + 8192 >= gpuCmdBufSize)) drain();
    begin();
    Vertex *v = vertices + used; used += n; return v;
}
static void state(const RndState *s, Texture *t, int alpha, int ztest, int zwrite, int atest, int mip)
{
    if(t)t->used_epoch=geometry_epoch;
    if(texenv_mode!=(t!=NULL)) {
        C3D_TexEnv *env=C3D_GetTexEnv(0); C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env,C3D_Both,t ? GPU_TEXTURE0 : GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env,C3D_Both,t ? GPU_MODULATE : GPU_REPLACE);
        texenv_mode=t!=NULL;
    }
    SaTextureFilter policy=sa_texture_filter(s->filter,mip);
    int filter=policy.linear?GPU_LINEAR:GPU_NEAREST;
    int mip_key=policy.mipmapped;
    int u=wrap(s->addr_u), v=wrap(s->addr_v);
    if (t && (bound_texture!=t || bound_filter!=filter || bound_u!=u || bound_v!=v || bound_mip!=mip_key)) {
        C3D_TexSetFilter(&t->tex,filter,filter);
        C3D_TexSetWrap(&t->tex,u,v);
        t->tex.maxLevel=policy.mipmapped?t->levels:0;
        C3D_TexBind(0,&t->tex);
        bound_texture=t; bound_filter=filter; bound_u=u; bound_v=v; bound_mip=mip_key;
    }
    int src=alpha ? blend(s->src_blend ? s->src_blend : 5) : GPU_ONE;
    int dst=alpha ? blend(s->dst_blend ? s->dst_blend : 6) : GPU_ZERO;
    if(!effect_valid || cached_src!=src || cached_dst!=dst)
        C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,src,dst,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
    if(!effect_valid || cached_atest!=atest)
        C3D_AlphaTest(atest != 0, atest == 3 ? GPU_LESS : atest == 2 ? GPU_GEQUAL : GPU_GREATER,
                      atest >= 2 ? 128 : 0);
    zwrite=!!zwrite;
    if(!effect_valid || cached_ztest!=ztest || cached_zwrite!=zwrite)
        C3D_DepthTest(ztest || zwrite,ztest==2 ? GPU_GREATER : ztest ? GPU_GEQUAL : GPU_ALWAYS,GPU_WRITE_COLOR | (zwrite ? GPU_WRITE_DEPTH : 0));
    cached_src=src; cached_dst=dst; cached_atest=atest;
    cached_ztest=ztest; cached_zwrite=zwrite; effect_valid=1;
}
static void draw(Vertex *v, unsigned n, GPU_Primitive_t primitive)
{
    stat_draws++; stat_vertices += n;
    bind_arena(0);
    C3D_DrawArrays(primitive, v-vertices, n);
}
static void flush3(void)
{
    if (!pending_count) return;
    uint64_t start=hle_pz_on ? svcGetSystemTick() : 0;
    const Rnd3State *s = &pending_state;
    float uv[4]={pending_us,-pending_vs,0,1};
    uniforms_for(pending_object ? pending_matrix : NULL, pending_object ? pending_fog : NULL, s->fog_color,0,pending_object ? uv : NULL,pending_object ? s : NULL);
    cull_face(pending_object ? (pending_cull == 1 ? GPU_CULL_BACK_CCW :
                 pending_cull == 2 ? GPU_CULL_FRONT_CCW : GPU_CULL_NONE) : GPU_CULL_NONE);
    state(&s->s, pending_texture, s->blend, s->ztest, s->zwrite, s->atest,pending_object);
    if (pending_object) {
        stat_draws++; stat_vertices+=pending_count;
        bind_arena(0);
        C3D_DrawElements(GPU_TRIANGLES,pending_index_count,C3D_UNSIGNED_SHORT,pending_indices);
    } else draw(pending_vertices, pending_count, GPU_TRIANGLES);
    pending_count = 0;
    if(hle_pz_on) stat_command_ticks+=svcGetSystemTick()-start;
}
void hle_gpu_bottom_view(int enabled, float sx, float sy, float tx, float ty)
{
    flush3();
    begin();
    if (enabled && !bottom_cleared) {
        C3D_RenderTargetClear(bottom_target, C3D_CLEAR_ALL, 0x000000ff, 0);
        bottom_cleared = 1;
    }
    on_bottom = enabled;
    bottom_sx=sx; bottom_sy=sy; bottom_tx=tx; bottom_ty=ty;
    C3D_FrameDrawOn(on_bottom ? bottom_target : target);
}

static float radar_opacity=1;
void hle_gpu_radar_opacity(float opacity){radar_opacity=opacity;}
void hle_gpu_draw2(const RndVtx *src, int n, const RndState *s, const uint8_t *rgba,
                   int w, int h, int sw, int sh, int lines)
{
    int quad=!on_bottom && !lines && n==6;
    int lowrider=quad && sa_lowrider_active();
    if(lowrider || (quad && sa_dance_active())) {
        const char *label=hle_raster_texture_label(s->raster);
        /* Both games use BDISPLY. DANCE reads actual face buttons, so
         * reuse only the transparent glyphs, never the stick emulation. */
        if(!lowrider) {
            static const char *face[]={"right","up","down","left"}; /* A X B Y */
            unsigned i=(unsigned)sa_control_art_index(label);
            if(i<4)label=face[i];
            else if(strcasecmp(label,"cring") && strcasecmp(label,"chit"))label="";
        }
        unsigned direction=sa_lowrider_direction(label);
        int ring=!strcasecmp(label,"cring") || !strcasecmp(label,"chit");
        if(direction || ring) {
            float x0=src[0].x,x1=x0,y0=src[0].y,y1=y0;
            for(int i=1;i<n;++i){x0=fminf(x0,src[i].x);x1=fmaxf(x1,src[i].x);y0=fminf(y0,src[i].y);y1=fmaxf(y1,src[i].y);}
            if(x1>x0 && y1>y0) {
                RndState cue=*s;
                if(direction) {
                    const uint8_t *buttons=sa_lowrider_pixels(label,&cue.raster,&w,&h);
                    if(buttons)rgba=buttons;else direction=0;
                }
                /* Native BDISPLY hit circle is x265 + 355*800/5300.
                 * Expand cue spacing around that time origin and enlarge
                 * letters without changing the script's rhythm or scoring. */
                float centre=((x0+x1)*.5f*(640.0f/sw)-318.5849f)*1.45f+240.0f;
                float width=direction ? 44.0f*w/32 : (x1-x0)*(640.0f/sw)*1.25f;
                float height=direction ? 44.0f*h/32 : (y1-y0)*(448.0f/sh)*1.25f;
                float ycentre=(y0+y1)*.5f*(448.0f/sh);
                RndVtx v[6];
                for(int i=0;i<n;++i) {
                    v[i]=src[i];v[i].x=centre+((src[i].x-x0)/(x1-x0)-.5f)*width;
                    v[i].y=ycentre+((src[i].y-y0)/(y1-y0)-.5f)*height;
                    if(direction)v[i].r=v[i].g=v[i].b=255;
                }
                /* A synthetic key avoids applying this relocation twice. */
                if(ring)cue.raster=0xfdc20000u+(label[1]=='r');
                if(direction){cue.vertex_alpha=1;cue.src_blend=5;cue.dst_blend=6;}
                cue.filter=1;
                hle_gpu_draw2(v,n,&cue,rgba,w,h,640,448,0);return;
            }
        }
    }
    /* Draw only the native free-aim siteM16 quarters on an LCD pixel grid.
     * Scope is texture identity, so radar, lock-on target256, rockets and
     * sniper overlays keep their own native rendering. */
    if(!on_bottom && !lines && n==6 && rgba && w>0 && h>0 &&
       (!strcmp(hle_raster_texture_label(s->raster),"siteM16")||!strcmp(hle_raster_texture_label(s->raster),"sitem16"))){
        float x0=src[0].x,x1=x0,y0=src[0].y,y1=y0;
        for(int i=1;i<n;i++){x0=fminf(x0,src[i].x);x1=fmaxf(x1,src[i].x);y0=fminf(y0,src[i].y);y1=fmaxf(y1,src[i].y);}
        int left=(int)floorf(x0*400/sw+.5f),right=(int)floorf(x1*400/sw+.5f);
        int top=(int)floorf(y0*240/sh+.5f),bottom=(int)floorf(y1*240/sh+.5f);
        int width=right-left,height=bottom-top;
        if(width<1)width=1;if(height<1)height=1;
        int rectangle=1;for(int i=0;i<n;i++)if((src[i].x!=x0&&src[i].x!=x1)||(src[i].y!=y0&&src[i].y!=y1))rectangle=0;
        if(rectangle && width<=64 && height<=64 && x1>x0 && y1>y0){
            static uint8_t cell[64*64*4];
            sa_reticle_reduce(cell,width,height,rgba,w,h);
            RndVtx q[6];for(int i=0;i<n;i++){
                q[i]=src[i];q[i].x=src[i].x==x0?left:left+width;q[i].y=src[i].y==y0?top:top+height;
            }
            RndState st=*s;st.raster=0xff010000u+width*128+height;st.filter=1;st.addr_u=st.addr_v=3;
            hle_gpu_draw2(q,n,&st,cell,width,height,400,240,0);return;
        }
    }
    flush3();
    if (lines) {
        for (int i = 0; i + 1 < n; i += 2) {
            float dx = src[i+1].x-src[i].x, dy = src[i+1].y-src[i].y;
            float len = sqrtf(dx*dx+dy*dy);
            if (len <= 0) continue;
            float nx = -dy/len*0.5f, ny = dx/len*0.5f;
            RndVtx q[4] = {src[i], src[i], src[i+1], src[i+1]};
            q[0].x+=nx; q[0].y+=ny; q[1].x-=nx; q[1].y-=ny;
            q[2].x-=nx; q[2].y-=ny; q[3].x+=nx; q[3].y+=ny;
            RndVtx tri[6] = {q[0], q[1], q[2], q[0], q[2], q[3]};
            hle_gpu_draw2(tri, 6, s, rgba, w, h, sw, sh, 0);
        }
        return;
    }
    RndState sharp;
    if(on_bottom&&pixel_font){sharp=*s;sharp.filter=1;s=&sharp;}
    RndState dimmed;
    if(on_bottom&&radar_opacity<1){dimmed=*s;dimmed.vertex_alpha=1;dimmed.src_blend=5;dimmed.dst_blend=6;s=&dimmed;}
    Texture *t = texture(s->raster, rgba, w, h,0);
    Vertex *v = reserve(n);
    for (int i = 0; i < n; ++i) {
        float x, y;
        if (on_bottom) {
            float px=src[i].x*(640.0f/sw)*bottom_sx+bottom_tx;
            float py=src[i].y*(448.0f/sh)*bottom_sy+bottom_ty;
            if(pixel_font){px=floorf(px+0.5f);py=floorf(py+0.5f);}
            x=2*px/320-1; y=1-2*py/240;
        } else { x=2*src[i].x/sw-1; y=1-2*src[i].y/sh; }
        v[i] = (Vertex){{y, -x, -0.5f, 1},
            {src[i].u * (t ? (float)w / t->tex.width : 1), 1-src[i].v * (t ? (float)h / t->tex.height : 1)},
            pack_color(src[i].r,src[i].g,src[i].b,src[i].a*(on_bottom?radar_opacity:1))};
    }
    uniforms(NULL, NULL, 0);
    cull_face(GPU_CULL_NONE);
    state(s, t, 1, 0, 0, 1,0); draw(v, n, GPU_TRIANGLES);
}
void hle_gpu_bottom_rect(float x0,float y0,float x1,float y1,int r,int g,int b,int a)
{
    RndVtx v[6] = {
        {x0,y0,0,0,r,g,b,a},{x1,y0,0,0,r,g,b,a},{x1,y1,0,0,r,g,b,a},
        {x0,y0,0,0,r,g,b,a},{x1,y1,0,0,r,g,b,a},{x0,y1,0,0,r,g,b,a}
    };
    RndState s={.src_blend=5,.dst_blend=6,.vertex_alpha=1};
    hle_gpu_draw2(v,6,&s,NULL,0,0,640,448,0);
}

void hle_gpu_skin3(const RndSkinVtx *src,unsigned n,const Rnd3State *s,
                   const float *m,const float *fog,int cull,const uint8_t *rgba,int w,int h,
                   const uint16_t *input_indices,unsigned count,const float (*bones)[12],unsigned bone_count,const RndSkinLight *lighting,int retained)
{
    if(hle_mainloop_iters && !gb(0x7005a0+104))frame_world=1;
    uint64_t start=hle_pz_on ? svcGetSystemTick() : 0;
    int direct_indices=retained==3;
    flush3();
    Texture *t=texture(s->s.raster,rgba,w,h,sa_texture_filter(s->s.filter,1).mipmapped);
    if(n>VERTICES || count>INDICES) hle_die(NULL,"skin draw too large");
    if((!retained && skin_used+n>VERTICES) || (!direct_indices && index_used+count>INDICES) ||
       (active && gpuCmdBufOffset+8192>=gpuCmdBufSize)) drain();
    begin();
    RndSkinVtx *v=skin_vertices+skin_used;
    uint64_t copy_start=hle_pz_on ? svcGetSystemTick() : 0;
    if(!retained) copy_vertex_bytes(v,src,n*sizeof *v);
    uint64_t index_start=hle_pz_on ? svcGetSystemTick() : 0;
    float us=t ? (float)w/t->tex.width : 1, vs=t ? (float)h/t->tex.height : 1;
    uint16_t *out=indices+index_used;
    const uint16_t *ix=direct_indices ? input_indices : out;
    if(!direct_indices) {
        if(retained) copy_vertex_bytes(out,input_indices,count*sizeof *out);
        else copy_indices_base(out,input_indices,count,skin_used);
    }
    uint64_t command_start=hle_pz_on ? svcGetSystemTick() : 0;
    if(hle_pz_on) {
        stat_copy_ticks+=command_start-copy_start;
        stat_vertex_copy_ticks+=index_start-copy_start;
        stat_index_ticks+=command_start-index_start;
        if(!retained) stat_vertex_bytes+=n*sizeof *v;
        if(!direct_indices) stat_index_bytes+=count*sizeof *ix;
    }
    float uv[4]={us,-vs,0,1};
    if(bones && (bone_count<1 || bone_count>8)) hle_die(NULL,"Invalid skin palette width");
    uniforms_for(m,fog,s->fog_color,bones ? (bone_count<=2 ? 5 : bone_count<=4 ? 6 : 1) : 2,uv,NULL);
    /* Zero padded slots: even zero weights must not multiply stale NaNs. */
    unsigned palette_width=bone_count<=2 ? 2 : bone_count<=4 ? 4 : 8;
    if(bones) for(unsigned b=0;b<palette_width;++b) for(int r=0;r<3;++r) {
        if(b<bone_count)
            set_uniform(bones_loc+b*3+r,bones[b][r],bones[b][3+r],bones[b][6+r],bones[b][9+r]);
        else set_uniform(bones_loc+b*3+r,0,0,0,0);
    }
    for(int r=0;r<3;++r) set_uniform(skin_normal_loc+r,lighting->normal[r][0],lighting->normal[r][1],lighting->normal[r][2],0);
    set_uniform(skin_ambient_loc,lighting->ambient[0],lighting->ambient[1],lighting->ambient[2],(s->material_mul>>24)/255.0f);
    for(int i=0;i<1;++i) {
        set_uniform(skin_direction_loc+i,lighting->direction[i][0],lighting->direction[i][1],lighting->direction[i][2],0);
        set_uniform(skin_diffuse_loc+i,lighting->diffuse[i][0],lighting->diffuse[i][1],lighting->diffuse[i][2],0);
    }
    cull_face(cull==1 ? GPU_CULL_BACK_CCW : cull==2 ? GPU_CULL_FRONT_CCW : GPU_CULL_NONE);
    state(&s->s,t,s->blend,s->ztest,s->zwrite,s->atest,1);
    if(retained) {
        bind_vertices(src,sizeof *src,6);
        bound_arena=-1;
    } else bind_arena(1);
    C3D_DrawElements(GPU_TRIANGLES,count,C3D_UNSIGNED_SHORT,ix);
    if(hle_pz_on) stat_command_ticks+=svcGetSystemTick()-command_start;
    if(!retained) skin_used+=n;
    if(!direct_indices) index_used+=count;
    stat_draws++; stat_vertices+=n;
    if(hle_pz_on) stat_submit_ticks+=svcGetSystemTick()-start;
}
void hle_gpu_mesh3(const RndGpuVtx *src, int n, int strip, const Rnd3State *s,
                   const float *m, const float *fog, int cull, const uint8_t *rgba, int w, int h,
                   const uint16_t *input_indices, unsigned num_indices, int retained)
{
    if(hle_mainloop_iters && !gb(0x7005a0+104))frame_world=1;
    uint64_t submit_start=hle_pz_on ? svcGetSystemTick() : 0;
    Texture *t = texture(s->s.raster, rgba, w, h,sa_texture_filter(s->s.filter,1).mipmapped);
    /* Cached linear geometry has an explicit write/free fence. Keep its local
       indices and bind it directly, as PSP does for compatible cached meshes. */
    if(retained && input_indices) {
        int direct_indices=retained==3;
        flush3();
        if(n<0 || n>VERTICES || num_indices>INDICES) hle_die(NULL,"retained mesh too large");
        if((!direct_indices && index_used+num_indices>INDICES) ||
           (active && gpuCmdBufOffset+8192>=gpuCmdBufSize)) drain();
        begin();
        uint64_t copy_start=hle_pz_on ? svcGetSystemTick() : 0;
        uint16_t *out=indices+index_used;
        const uint16_t *ix=direct_indices ? input_indices : out;
        if(!direct_indices) copy_vertex_bytes(out,input_indices,num_indices*sizeof *out);
        uint64_t command_start=hle_pz_on ? svcGetSystemTick() : 0;
        if(hle_pz_on) {
            stat_copy_ticks+=command_start-copy_start;
            stat_index_ticks+=command_start-copy_start;
            if(!direct_indices) stat_index_bytes+=num_indices*sizeof *ix;
        }
        float uv[4]={t ? (float)w/t->tex.width : 1,t ? -(float)h/t->tex.height : -1,0,1};
        if(s->compact==2)sa_world_uv16_adjust(uv,s->compact_uv);
        uniforms_for(m,fog,s->fog_color,s->compact==2 ? 4 : s->compact ? 3 : 0,uv,s);
        cull_face(cull==1 ? GPU_CULL_BACK_CCW : cull==2 ? GPU_CULL_FRONT_CCW : GPU_CULL_NONE);
        state(&s->s,t,s->blend,s->ztest,s->zwrite,s->atest,1);
        bind_vertices(src,s->compact==2 ? sizeof(RndUv16Vtx) : s->compact ? sizeof(RndCompactVtx) : sizeof *src,3);bound_arena=-1;
        C3D_DrawElements(GPU_TRIANGLES,num_indices,C3D_UNSIGNED_SHORT,ix);
        if(!direct_indices) index_used+=num_indices;
        stat_draws++; stat_vertices+=n;
        if(hle_pz_on) {
            stat_command_ticks+=svcGetSystemTick()-command_start;
            stat_submit_ticks+=svcGetSystemTick()-submit_start;
        }
        return;
    }
    if (pending_count && (!pending_object || pending_texture != t || pending_cull != cull ||
        memcmp(&pending_state,s,sizeof *s) || memcmp(pending_matrix,m,sizeof pending_matrix) ||
        memcmp(pending_fog,fog,sizeof pending_fog))) flush3();
    unsigned count = input_indices ? num_indices : strip ? (n-2)*3 : n;
    if(index_used+count>INDICES) drain();
    Vertex *v = reserve(n);
    if (!pending_count) {
        pending_vertices=v; pending_state=*s; pending_texture=t; pending_object=1; pending_cull=cull;
        pending_indices=indices+index_used; pending_index_count=0;
        memcpy(pending_matrix,m,sizeof pending_matrix); memcpy(pending_fog,fog,sizeof pending_fog);
        pending_us=t ? (float)w/t->tex.width : 1;
        pending_vs=t ? (float)h/t->tex.height : 1;
    }
    /* Keep each source vertex once; join tiny strips with triangle indices. */
    uint64_t copy_start=hle_pz_on ? svcGetSystemTick() : 0;
    copy_vertex_bytes(v,src,n*sizeof *v);
    uint64_t index_start=hle_pz_on ? svcGetSystemTick() : 0;
    unsigned base=v-vertices;
    uint16_t *ix=indices+index_used;
    if(input_indices) {
        copy_indices_base(ix,input_indices,count,base);
    } else if (strip) {
        for (int i=0;i<n-2;++i) {
            ix[i*3]=base+i+(i&1); ix[i*3+1]=base+i+1-(i&1); ix[i*3+2]=base+i+2;
        }
    } else for(unsigned i=0;i<count;++i) ix[i]=base+i;
    if(hle_pz_on) {
        uint64_t end=svcGetSystemTick();
        stat_copy_ticks+=end-copy_start;
        stat_vertex_copy_ticks+=index_start-copy_start;
        stat_index_ticks+=end-index_start;
        stat_vertex_bytes+=n*sizeof *v; stat_index_bytes+=count*sizeof *ix;
    }
    pending_count += n; index_used+=count; pending_index_count+=count;
    if(hle_pz_on) stat_submit_ticks+=svcGetSystemTick()-submit_start;
}
void hle_gpu_draw3(const Rnd3Vtx *src, int n, const Rnd3State *s, const uint8_t *rgba, int w, int h)
{
    if(hle_mainloop_iters && !gb(0x7005a0+104))frame_world=1;
    Texture *t = texture(s->s.raster, rgba, w, h,sa_texture_filter(s->s.filter,1).mipmapped);
    /* The host geometry adapter emits one triangle per call. Coalesce only
       consecutive equal-state draws, preserving transparency and draw order. */
    if (pending_count && (pending_object || pending_texture != t || memcmp(&pending_state, s, sizeof *s))) flush3();
    Vertex *v = reserve(n);
    if (!pending_count) {
        pending_vertices = v; pending_state = *s; pending_texture = t;
        pending_object = 0;
    }
    for (int i = 0; i < n; ++i) {
        float cw = src[i].q > 0 ? 1.0f / src[i].q : 1.0f;
        float f = fmaxf(0, fminf(1, src[i].fog));
        v[i] = (Vertex){{src[i].y*cw, -src[i].x*cw, -src[i].z/65535*cw, cw},
            {src[i].u*(t ? (float)w/t->tex.width : 1), 1-src[i].v*(t ? (float)h/t->tex.height : 1)},
            pack_color(src[i].r*f+(s->fog_color&255)*(1-f),
             src[i].g*f+((s->fog_color>>8)&255)*(1-f),
             src[i].b*f+((s->fog_color>>16)&255)*(1-f),src[i].a)};
    }
    pending_count += n;
}
void hle_gpu_clear(const uint8_t *rgba, int mode)
{
    if (!(mode & 3)) return;
    drain();
    /* FrameBegin clears the queue. Enqueue the fill AFTER it, otherwise the
       next draw silently discards the clear and retains old color/depth. */
    begin();
    C3D_RenderTargetClear(target, (mode&1 ? C3D_CLEAR_COLOR : 0) | (mode&2 ? C3D_CLEAR_DEPTH : 0),
                         rgba[0]<<24 | rgba[1]<<16 | rgba[2]<<8 | rgba[3], 0);
}
/* PSP's time/weather grade: destination RGB multiplied by channel factors.
   This is submitted before HUD, without reading the framebuffer back to CPU. */
int hle_gpu_postfx_mul(const float k[3])
{
    float rem[3]={k[0],k[1],k[2]};
    int passes=0;
    for(int pass=0;pass<3;++pass) {
        uint32_t src=0,fix=0;
        float m[3]; int identity=1;
        for(int c=0;c<3;++c) {
            float r=rem[c]>=0 ? rem[c] : 0;
            m[c]=r>2 ? 2 : r;
            int f=0,s;
            if(m[c]>1) { f=255; s=(int)((m[c]-1)*256); }
            else s=(int)(m[c]*256);
            if(s>255) s=255;
            if(!((f==255 && s==0) || (f==0 && s==255))) identity=0;
            src|=(uint32_t)s<<(8*c); fix|=(uint32_t)f<<(8*c);
        }
        if(identity) break;
        flush3();
        Vertex *v=reserve(6);
        static const float xy[6][2]={{-1,-1},{1,-1},{1,1},{-1,-1},{1,1},{-1,1}};
        for(int i=0;i<6;++i) v[i]=(Vertex){{xy[i][0],xy[i][1],-0.5f,1},{0,0},src|0xff000000u};
        uniforms(NULL,NULL,0);
        cull_face(GPU_CULL_NONE);
        C3D_TexEnv *env=C3D_GetTexEnv(0); C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env,C3D_Both,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE); texenv_mode=0;
        C3D_AlphaTest(false,GPU_ALWAYS,0);
        C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
        C3D_BlendingColor(fix);
        C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_DST_COLOR,GPU_CONSTANT_COLOR,GPU_ZERO,GPU_ONE);
        draw(v,6,GPU_TRIANGLES);
        effect_valid=0; /* Next world/HUD draw restores its blend/depth/alpha state. */
        ++passes;
        for(int c=0;c<3;++c) rem[c]=m[c]>0 ? rem[c]/m[c] : 1;
    }
    return passes;
}
/* Original TEARGAS texture and growth/rotation/fade, fixed to LCD axes.
 * The shared animation header is also used by the inspected motion preview. */
#include "sa_ceiling_smoke.h"
#include "sa_ceiling_smoke_art.h"
extern int sa_finale_smoke_visible(void);
void sa_ceiling_smoke_draw(void){
 if(!sa_finale_smoke_visible() || sa_loading_map_active() || !frame_world)return;
 SaCeilingPuff puff[SA_CEILING_PUFFS];
 float seconds=hle_plat_pace_now_us()/1000000.0f;
 sa_ceiling_puffs(seconds,puff);
 static SaSmokeSway sway;
 uint32_t camera_matrix=gw(0x6ff190+20);
 if(camera_matrix>=0x100000 && camera_matrix<0x2000000-64){
  float forward[3];memcpy(forward,gptr(camera_matrix+32,12),12);
  float yaw=atan2f(forward[1],forward[0]);
  float pitch=atan2f(forward[2],hypotf(forward[0],forward[1]));
  if(isfinite(yaw)&&isfinite(pitch))sa_ceiling_sway(&sway,seconds,yaw,pitch,puff);
 }
 RndVtx v[SA_CEILING_PUFFS*6];unsigned n=0;
 static const int order[6]={0,1,2,0,2,3};
 static const float xy[4][2]={{-1,-1},{1,-1},{1,1},{-1,1}},uv[4][2]={{0,0},{1,0},{1,1},{0,1}};
 for(unsigned i=0;i<SA_CEILING_PUFFS;i++){
  SaCeilingPuff*p=&puff[i];if(!p->alpha)continue;
  float co=cosf(p->angle)*p->size*.5f,si=sinf(p->angle)*p->size*.5f;
  for(unsigned j=0;j<6;j++){unsigned k=order[j];float x=xy[k][0],y=xy[k][1];
   v[n++]=(RndVtx){p->x+x*co-y*si,p->y+x*si+y*co,uv[k][0],uv[k][1],p->shade,p->shade,p->shade,p->alpha};
  }
 }
 RndState st={.raster=0xff000021u,.src_blend=5,.dst_blend=6,.vertex_alpha=1,.filter=2,.addr_u=3,.addr_v=3};
 if(n)hle_gpu_draw2(v,n,&st,sa_ceiling_smoke_rgba,32,32,400,240,0);
}

static void bottom_controls(void)
{
    /* Only draw over a HUD frame, never over the clear-only cutscene screen. */
    if (!bottom_cleared || !sa_touch_visible()) return;
    hle_gpu_bottom_view(1,1,1,0,0);
    for (unsigned i=0;i<sizeof(sa_touch_parts)/sizeof(sa_touch_parts[0]);++i) {
        float x=sa_touch_parts[i].x,y=sa_touch_parts[i].y;
        float x1=x+sa_touch_parts[i].w,y1=y+sa_touch_parts[i].h;
        RndVtx v[6]={
            {x,y,0,0,SA_THEME_R,SA_THEME_G,SA_THEME_B,255},
            {x1,y,1,0,SA_THEME_R,SA_THEME_G,SA_THEME_B,255},
            {x1,y1,1,1,SA_THEME_R,SA_THEME_G,SA_THEME_B,255},
            {x,y,0,0,SA_THEME_R,SA_THEME_G,SA_THEME_B,255},
            {x1,y1,1,1,SA_THEME_R,SA_THEME_G,SA_THEME_B,255},
            {x,y1,0,1,SA_THEME_R,SA_THEME_G,SA_THEME_B,255}
        };
        /* Reserved host-only raster keys cannot alias guest EE RAM. */
        RndState st={.raster=0xff000001u+i,.src_blend=5,.dst_blend=6,.vertex_alpha=1};
        hle_gpu_draw2(v,6,&st,sa_touch_parts[i].rgba,
            sa_touch_parts[i].w,sa_touch_parts[i].h,640,448,0);
    }
    hle_gpu_bottom_view(0,1,1,0,0);
}
static aptHookCookie sa_apt_cookie;
static int sa_apt_paused,sa_apt_resume_pending;
static uint64_t sa_suspend_at;
extern void audio_host_3ds_suspend(int);
extern void sa_bgm_suspend(int);
extern void audio_host_3ds_release_files(void);
extern void hle_disc_release_cached_files(void);
extern void hle_3ds_audio_io_suspend(int);
extern void hle_plat_disc_lock(void);
extern void hle_plat_disc_unlock(void);
static void sa_system_apt_release(int resume){
 if(!sa_apt_paused)return;
 /* Called after aptMainLoop/library applet returns, AFTER aptDspWakeup.
  * Also used before shutdown: a disk reader must never be joined while
  * the main thread still holds its backend lock. */
 hle_plat_disc_unlock();hle_3ds_audio_io_suspend(0);
 hle_plat_pace_adjust(hle_plat_pace_now_us()-sa_suspend_at);
 if(resume){sa_bgm_suspend(0);audio_host_3ds_suspend(0);}sa_apt_paused=sa_apt_resume_pending=0;
}
void sa_system_apt_finish(void){sa_system_apt_release(1);}
void sa_system_apt_close(void){sa_system_apt_release(0);}
int sa_system_mainloop(void){int live=aptMainLoop();if(!live)sa_system_apt_close();else if(sa_apt_resume_pending)sa_system_apt_finish();return live;}
static void sa_gpu_apt_event(APT_HookType type,void*unused){
 (void)unused;
 if((type==APTHOOK_ONSUSPEND || type==APTHOOK_ONSLEEP)&&!sa_apt_paused){
  sa_apt_paused=1;sa_suspend_at=hle_plat_pace_now_us();
  sa_bgm_suspend(1);audio_host_3ds_suspend(1);hle_3ds_audio_io_suspend(1);hle_plat_disc_lock();
  audio_host_3ds_release_files();hle_disc_release_cached_files();
  hle_gpu_movie_wait();
  /* Publish a settled standard 2D LCD pair before HOME imports capture
   * metadata. Keep the OP's temporary RGB565 interval unchanged. */
  if(type==APTHOOK_ONSUSPEND && !gfxIs3D() && gfxGetScreenFormat(GFX_TOP)==GSP_BGR8_OES && gfxGetScreenFormat(GFX_BOTTOM)==GSP_BGR8_OES){
   gfxScreenSwapBuffers(GFX_TOP,false);gfxScreenSwapBuffers(GFX_BOTTOM,false);gspWaitForVBlank();
  }
 }else if((type==APTHOOK_ONRESTORE || type==APTHOOK_ONWAKEUP)&&sa_apt_paused){
  effect_valid=0;bound_texture=NULL;cached_cull=-1;sa_apt_resume_pending=1;
 }
}
void hle_gpu_movie_wait(void)
{
    if(!gpu_ready)return;
    flush3();
    if(active){hle_hitch_us[HITCH_GESYNC]+=finish_early();flush_buffers();C3D_FrameEnd(GX_CMDLIST_FLUSH);active=0;}
    /* A normal async flip may still own the GPU queue even when active==0.
     * HOME/movie handoff needs the completed LCD pair, not only a VBlank. */
    uint64_t began=hle_hitch_now_us();
    C3D_FrameWaitDone();
    hle_hitch_us[HITCH_GESYNC]+=hle_hitch_now_us()-began;
    C3D_FrameSync();
}
static void bottom_loading_map(void)
{
    const uint8_t *rgba=sa_loading_map_pixels();
    if(!rgba)return;
    hle_gpu_bottom_view(1,1,1,0,0);
    RndVtx v[6]={
        {0,0,0,0,255,255,255,255},{320,0,1,0,255,255,255,255},{320,240,1,1,255,255,255,255},
        {0,0,0,0,255,255,255,255},{320,240,1,1,255,255,255,255},{0,240,0,1,255,255,255,255}
    };
    RndState st={.raster=0xff000010u,.src_blend=5,.dst_blend=6,.vertex_alpha=1};
    hle_gpu_draw2(v,6,&st,rgba,320,240,640,448,0);
    hle_gpu_bottom_view(0,1,1,0,0);
}
void hle_gpu_memory_report(void)
{
    extern u32 __ctru_heap_size,__ctru_linear_heap_size;
    struct mallinfo m=mallinfo();unsigned free_linear=linearSpaceFree();
    LOG("3DS memory: normal allocated %u / %u KiB; linear used %u / %u KiB; textures %u / %u KiB\n",
        (unsigned)m.uordblks/1024,(unsigned)(__ctru_heap_size/1024),
        (unsigned)((__ctru_linear_heap_size-free_linear)/1024),(unsigned)(__ctru_linear_heap_size/1024),texbytes/1024,texture_budget/1024);
}
void hle_gpu_flip(void)
{
    static unsigned memory_frames;
    if((++memory_frames&511)==0)hle_gpu_memory_report();
    if(frame_world)sa_boot_world_presented();
    int hold_bottom=sa_pause_bottom_hold();
    extern int sa_cutscene_gate_black(void);
    if(sa_cutscene_gate_black()){
        hle_gpu_bottom_view(0,1,1,0,0);
        hle_gpu_bottom_rect(0,0,640,448,0,0,0,255);
    }
    if(sa_loading_map_active())bottom_loading_map();
    else bottom_controls();
    flush3();
    /* A clear or texture eviction may have drained the last batch already. */
    begin();
    if (!bottom_cleared && !hold_bottom) {
        C3D_RenderTargetClear(bottom_target, C3D_CLEAR_ALL, 0x000000ff, 0);
        bottom_cleared=1;
    }
    /* A clear-only cutscene/menu frame still needs a bottom LCD transfer.
     * FrameBufClear does not set the render target's used flag. */
    if(!hold_bottom)C3D_FrameDrawOn(bottom_target);
    C3D_FrameDrawOn(target);
    C3D_RenderTargetSetOutput(hold_bottom ? NULL : bottom_target, GFX_BOTTOM, GFX_LEFT,
        GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0)
        | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8)
        | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT,
        GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0)
        | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8)
        | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    flush_buffers();
    /* Textures and vertex arenas are flushed explicitly; only commands here. */
    if(early_submits){
        /* Final publication and queue completion are serialized in the local
         * SDK adapter. Keep all resource epochs until the next normal fence;
         * the CPU can now prepare the next frame while this tail executes. */
        hle_c3d_frame_end_async(GX_CMDLIST_FLUSH);
        early_submits=0;++async_frames;
    }else C3D_FrameEnd(GX_CMDLIST_FLUSH);
    active = 0;
    sa_boot_frame_presented();
    bottom_cleared=0; on_bottom=0; frame_world=0;
    /* APT may suspend or terminate graphics services. Never enter it while
       the current guest frame still owns an unsubmitted command batch. */
    if (!sa_system_mainloop()) hle_plat_exit(0);
    if (hle_pz_on && ++stat_frames == 10) {
        LOG("PICA per frame: draws %u verts %u uploads %u KiB %u drains %u upload %.1f ms wait %.1f ms submit %.1f ms\n",
            stat_draws/10, stat_vertices/10, stat_uploads/10, stat_bytes/10240, stat_drains/10,
            (double)stat_upload_ticks*100.0/SYSCLOCK_ARM11, (double)stat_wait_ticks*100.0/SYSCLOCK_ARM11,
            (double)stat_submit_ticks*100.0/SYSCLOCK_ARM11);
        LOG("PICA CPU split per frame: buffer copy/index %.1f ms, command emission %.1f ms (instrumented spans)\n",
            (double)stat_copy_ticks*100.0/SYSCLOCK_ARM11,(double)stat_command_ticks*100.0/SYSCLOCK_ARM11);
        LOG("PICA copy detail per frame: vertices %.2f ms %llu KiB, index preparation %.2f ms %llu KiB (instrumented spans)\n",
            (double)stat_vertex_copy_ticks*100.0/SYSCLOCK_ARM11,(unsigned long long)(stat_vertex_bytes/10240),
            (double)stat_index_ticks*100.0/SYSCLOCK_ARM11,(unsigned long long)(stat_index_bytes/10240));
        uint64_t context_ticks,packet_ticks; unsigned samples;
        hle_c3d_draw_sample(&context_ticks,&packet_ticks,&samples);
        LOG("PICA indexed sample (1/16): context %.2f ms/frame, packet %.2f ms/frame, %u samples/10 frames; CPU estimates\n",
            (double)context_ticks*1600.0/SYSCLOCK_ARM11,
            (double)packet_ticks*1600.0/SYSCLOCK_ARM11,samples);
        uint64_t parts[7]; hle_c3d_context_parts(parts);
        LOG("PICA context parts (1/16) ms/frame: program %.2f attributes %.2f buffers %.2f effect %.2f texture %.2f combiner %.2f uniforms %.2f; sampled timer overhead included\n",
            parts[0]*1600.0/SYSCLOCK_ARM11,parts[1]*1600.0/SYSCLOCK_ARM11,
            parts[2]*1600.0/SYSCLOCK_ARM11,parts[3]*1600.0/SYSCLOCK_ARM11,
            parts[4]*1600.0/SYSCLOCK_ARM11,parts[5]*1600.0/SYSCLOCK_ARM11,
            parts[6]*1600.0/SYSCLOCK_ARM11);
        stat_frames=stat_draws=stat_vertices=stat_uploads=stat_bytes=stat_drains=0;
        stat_upload_ticks=stat_wait_ticks=stat_submit_ticks=0;
        stat_copy_ticks=stat_command_ticks=0;
        stat_vertex_copy_ticks=stat_index_ticks=stat_vertex_bytes=stat_index_bytes=0;
    }
}
int hle_gpu_init(void)
{
    if (sa_device_white != 0xffffffffu) return 0;
    if (!C3D_Init(0x100000)) return 0;
    /* As in the existing GTA 3DS backend, sample camera-space fog after
       interpolation and mix after texturing. Alpha remains untouched. */
    if(!C3D_TexInit(&fog_texture,128,8,GPU_RGBA8)) return 0;
    uint8_t *fog_pixels=fog_texture.data;
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<128;++x) {
        unsigned offset=4*((x>>3)*64+morton(x,y));
        float t=x/127.0f;
        fog_pixels[offset]=(uint8_t)(255.0f*t*t*(3.0f-2.0f*t)+0.5f);
        fog_pixels[offset+1]=fog_pixels[offset+2]=fog_pixels[offset+3]=255;
    }
    C3D_TexSetFilter(&fog_texture,GPU_LINEAR,GPU_LINEAR);
    C3D_TexSetWrap(&fog_texture,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    C3D_TexFlush(&fog_texture);
    target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (!target) return 0;
    bottom_target = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (!bottom_target) { C3D_RenderTargetDelete(target); target=NULL; C3D_Fini(); return 0; }
    shader = DVLB_ParseFile((u32 *)gpu_shader, sizeof gpu_shader);
    if (!shader || shader->numDVLE!=5) hle_die(NULL, "PICA shader parse failed");
    shaderProgramInit(&program);
    if (shaderProgramSetVsh(&program, &shader->DVLE[0]) < 0) hle_die(NULL, "PICA shader instance failed");
    input_scale_loc=shaderInstanceGetUniformLocation(program.vertexShader,"inputscale");
    if(input_scale_loc<0) hle_die(NULL,"Missing input scale");
    material_mul_loc=shaderInstanceGetUniformLocation(program.vertexShader,"materialmul");
    material_add_loc=shaderInstanceGetUniformLocation(program.vertexShader,"materialadd");
    if(material_mul_loc<0 || material_add_loc<0) hle_die(NULL,"Missing world material uniforms");
    transform_loc = shaderInstanceGetUniformLocation(program.vertexShader, "transform");
    fogrow_loc = shaderInstanceGetUniformLocation(program.vertexShader, "fogrow");
    fogcolor_loc = shaderInstanceGetUniformLocation(program.vertexShader, "fogcolor");
    uv_loc = shaderInstanceGetUniformLocation(program.vertexShader, "uvadjust");
    if (transform_loc < 0 || fogrow_loc < 0 || fogcolor_loc < 0 || uv_loc<0) hle_die(NULL, "Missing PICA uniforms");
    /* Bundled libctru leaves this count uninitialized when a shader has no
       float constants. Our pass-through shader has none: avoid null reads. */
    if (!program.vertexShader->float24Uniforms) program.vertexShader->numFloat24Uniforms = 0;
    shaderProgramInit(&skin_program);
    if(shaderProgramSetVsh(&skin_program,&shader->DVLE[1])<0) hle_die(NULL,"PICA skin shader instance failed");
    if(!skin_program.vertexShader->float24Uniforms) skin_program.vertexShader->numFloat24Uniforms=0;
    shaderProgramInit(&rigid_program);
    if(shaderProgramSetVsh(&rigid_program,&shader->DVLE[2])<0) hle_die(NULL,"PICA rigid shader instance failed");
    if(!rigid_program.vertexShader->float24Uniforms) rigid_program.vertexShader->numFloat24Uniforms=0;
    shaderProgram_s *variants[]={&skin2_program,&skin4_program};
    for(unsigned v=0;v<2;++v) {
        shaderProgramInit(variants[v]);
        if(shaderProgramSetVsh(variants[v],&shader->DVLE[3+v])<0)
            hle_die(NULL,"PICA small palette shader failed");
        if(!variants[v]->vertexShader->float24Uniforms) variants[v]->vertexShader->numFloat24Uniforms=0;
        const char *names[]={"transform","fogrow","fogcolor","uvadjust","bones","normalworld","lightambient","lightdir","lightdiffuse"};
        for(unsigned u=0;u<sizeof(names)/sizeof(*names);++u)
            if(shaderInstanceGetUniformLocation(variants[v]->vertexShader,names[u])!=
               shaderInstanceGetUniformLocation(skin_program.vertexShader,names[u]))
                hle_die(NULL,"PICA small palette uniform layout mismatch");
    }
    const char *shared_uniforms[]={"transform","fogrow","fogcolor","uvadjust","normalworld","lightambient","lightdir","lightdiffuse"};
    for(unsigned i=0;i<sizeof(shared_uniforms)/sizeof(*shared_uniforms);++i)
        if(shaderInstanceGetUniformLocation(rigid_program.vertexShader,shared_uniforms[i])!=
           shaderInstanceGetUniformLocation(skin_program.vertexShader,shared_uniforms[i]))
            hle_die(NULL,"PICA rigid/skin uniform layout mismatch");
    skin_transform_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"transform");
    skin_fogrow_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"fogrow");
    skin_fogcolor_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"fogcolor");
    bones_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"bones");
    skin_uv_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"uvadjust");
    skin_normal_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"normalworld");
    skin_ambient_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"lightambient");
    skin_direction_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"lightdir");
    skin_diffuse_loc=shaderInstanceGetUniformLocation(skin_program.vertexShader,"lightdiffuse");
    if(skin_normal_loc<0 || skin_ambient_loc<0 || skin_direction_loc<0 || skin_diffuse_loc<0)
        hle_die(NULL,"Missing PICA lighting uniforms");
    if(skin_transform_loc<0 || skin_fogrow_loc<0 || skin_fogcolor_loc<0 || bones_loc<0 || skin_uv_loc<0)
        hle_die(NULL,"Missing PICA skin uniforms");
    C3D_AttrInfo *ai = C3D_GetAttrInfo(); AttrInfo_Init(ai);
    AttrInfo_AddLoader(ai, 0, GPU_FLOAT, 4); AttrInfo_AddLoader(ai, 1, GPU_FLOAT, 2);
    AttrInfo_AddLoader(ai, 2, GPU_UNSIGNED_BYTE, 4);
    vertices = linearAlloc(VERTICES * sizeof *vertices);
    skin_vertices = linearAlloc(VERTICES * sizeof *skin_vertices);
    indices = linearAlloc(INDICES * sizeof *indices);
    if (!vertices || !indices || !skin_vertices) return 0;
    unsigned free_linear = linearSpaceFree();
    texture_budget = free_linear > SA_PICA_RESERVED_BYTES ? free_linear-SA_PICA_RESERVED_BYTES : free_linear/2;
    if(texture_budget > TEX_BUDGET) texture_budget=TEX_BUDGET;
    LOG("PICA texture cache: %u slots, %u KiB budget (%u KiB free linear)\n",
        TEXTURES,texture_budget/1024,free_linear/1024);
    gpu_ready=1;
    aptHook(&sa_apt_cookie,sa_gpu_apt_event,NULL);
    hle_gpu_memory_report();
    LOG("PICA hardware rasterizer initialized\n");
    return 1;
}
void hle_gpu_close(void)
{
    if(!gpu_ready) return;
    aptUnhook(&sa_apt_cookie);
    gpu_ready=0;
    drain();
    for (unsigned i = 0; i < TEXTURES; ++i) remove_tex(&textures[i]);
    C3D_TexDelete(&fog_texture);
    linearFree(vertices); linearFree(indices); shaderProgramFree(&program);
    linearFree(skin_vertices); shaderProgramFree(&skin_program); shaderProgramFree(&rigid_program); shaderProgramFree(&skin2_program); shaderProgramFree(&skin4_program); DVLB_Free(shader);
    C3D_RenderTargetDelete(bottom_target); C3D_RenderTargetDelete(target); C3D_Fini();
}
