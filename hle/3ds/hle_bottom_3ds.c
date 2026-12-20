#include "hle.h"
#include "hle_gpu.h"
#include "sa_bottom_layout.h"
#include "sa_radar_rect.h"
#include "sa_radar_hold.h"
#include "sa_hud_3ds.h"
#include <string.h>
static unsigned radar_scope,hud_scope;
static int radar_drawn;
static void flush_fonts(R5900Ctx *c);
extern void fn_003c50f0(R5900Ctx *);
static void flush_sprites(R5900Ctx *c) { R5900Ctx saved=*c;c->r[4].w[0]=0x836df0;fn_003c50f0(c);*c=saved; }
static void radar_view(void)
{
    float sx=120.0f/47.0f, sy=120.0f/38.0f;
    hle_gpu_bottom_view(1,sx,sy,120-87*sx,120-382*sy);
}
extern void fn_0026d3c0__guest(R5900Ctx *);
extern void fn_0026d150__guest(R5900Ctx *);
static void radar_icon(R5900Ctx *c,void (*guest)(R5900Ctx *),int rotating)
{
    if(!radar_scope){guest(c);return;}
    flush_sprites(c);
    float x=c->fpr[12].f,y=c->fpr[13].f;
    float px=120+(x-87)*(120.0f/47),py=120+(y-382)*(120.0f/38);
    /* LCS: 9px half-size in LCD pixels, independent of map expansion. */
    float size=rotating?1.0f:9.0f/8;
    if(rotating==1)c->r[5].d[0]=c->r[6].d[0]=9;
    hle_gpu_bottom_view(1,size,size,px-x*size,py-y*size);
    guest(c);
    flush_sprites(c);
    radar_view();
}
HLE(0026d3c0){radar_icon(c,fn_0026d3c0__guest,0);}
HLE(0026d150){
    /* Aircraft attitude overlay spans the radar; it is not a point icon. */
    if(c->r[4].w[0]==0x7046fc){fn_0026d150__guest(c);return;}
    radar_icon(c,fn_0026d150__guest,1);
}
extern void fn_0026c710__guest(R5900Ctx *);
HLE(0026c710){radar_icon(c,fn_0026c710__guest,2);}

extern void fn_002ac960__guest(R5900Ctx *);
extern void fn_002a8820(R5900Ctx *);

static void flush_fonts(R5900Ctx *c)
{
    /* CFont batches vertices. Submit old top-screen text before switching;
     * flush radar captions on the bottom before restoring the world target. */
    R5900Ctx saved = *c;
    fn_002a8820(c);
    *c = saved;
}
HLE(002ac960)
{
    if(!sa_radar_begin(c))return;
    if(hud_scope)radar_drawn=1;
    flush_fonts(c);
    /* PAL radar is centered on (87,382), with radii (47,38). The map,
     * rotating plane ring, altitude indicator and blips share this mapping. */
    radar_view();
    ++radar_scope;
    fn_002ac960__guest(c);
    --radar_scope;
    flush_fonts(c);
    sa_radar_end();
    hle_gpu_bottom_view(0,1,1,0,0);
}
extern void fn_002abd00__guest(R5900Ctx *);
HLE(002abd00)
{
    /* L stats replace the radar only on the original single screen. */
    R5900Ctx saved=*c;fn_002ac960(c);*c=saved;
    fn_002abd00__guest(c);
}

/* Scope font relocation narrowly: all other menu/subtitle/mission printing
 * continues through the original top-screen path. */
static unsigned player_info, status_item, wanted;
static float status_y;
static int armour_drawn,empty_armour;
static float bar_sx,bar_sy,bar_mid;
static uint32_t health_width=54,health_height=9,health_flags[3]={0,0,1};
static int pending_info,pending_wanted;
static R5900Ctx info_ctx,wanted_ctx;
extern void fn_002b01a0__guest(R5900Ctx *);
extern void fn_002ab500__guest(R5900Ctx *);
extern void fn_002a7020__guest(R5900Ctx *);
extern void fn_002aa4d0__guest(R5900Ctx *);
extern void fn_002a9c60__guest(R5900Ctx *);
extern void fn_002a99e0__guest(R5900Ctx *);
extern void fn_002a9b40__guest(R5900Ctx *);
extern void fn_002a9f20__guest(R5900Ctx *);
extern void fn_002aa150__guest(R5900Ctx *);
HLE(002ab500)
{
    if(hud_scope) {info_ctx=*c;pending_info=1;return;}
    flush_fonts(c);
    ++player_info;
    fn_002ab500__guest(c);
    --player_info;
    flush_fonts(c);
}
HLE(002aa4d0)
{
    if(hud_scope) {wanted_ctx=*c;pending_wanted=1;return;}
    flush_fonts(c);
    ++wanted;
    fn_002aa4d0__guest(c);
    --wanted;
    flush_fonts(c);
}
HLE(002a7020)
{
    if ((!player_info && !wanted && status_item!=3) || (status_item && status_item!=3)) {
        fn_002a7020__guest(c);return;
    }
    float x=c->fpr[12].f,y=c->fpr[13].f;
    flush_fonts(c);
    if(wanted) {
        /* Both passes use the SAME native star glyph/font1. Normalize their
         * different native scales and baselines onto the same pixel geometry;
         * keep the native colours, blinking and outline state. */
        float origin=611;
        float scale[2],large[2]={0.5646666884f*1.30f,1.0540446043f*1.30f};
        void *font_scale=gptr(0x7c0000+12196,8);
        memcpy(scale,font_scale,8);memcpy(font_scale,large,8);
        c->fpr[12].f=616-(origin-x)*((23.0f+2.0f*640/400)/18);
        c->fpr[13].f=28;
        hle_gpu_bottom_view(0,1,1,0,0);
        fn_002a7020__guest(c);flush_fonts(c);
        memcpy(font_scale,scale,8);
        return;
    }
    if(player_info&&y>=60&&status_item!=3 &&
       hle_gpu_cash_text(gptr(c->r[4].w[0],13),gptr(0x7c0000+12192,4))){
        static int reported;
        if(!reported){reported=1;LOG("HUD cash: native PAL byte string -> LCS numbers; original colour/alpha preserved\n");}
        return;
    }
    unsigned char saved[3],*align=gptr(0x7c0000+12216,3);
    memcpy(saved,align,3);align[0]=0;align[1]=1;align[2]=0;
    /* Centre inside the ORIGINAL safe canvas first. Centring at native x608
     * clipped the final cash glyph before the bottom-screen transform. */
    int cash=player_info&&y>=60;
    unsigned char *edge=gptr(0x7c0000+12251,2),saved_edge[2];
    memcpy(saved_edge,edge,2);
    /* Native cash outlines are 2 logical pixels; after compression the strokes
     * close up digit counters. Keep a one-unit outline only for this print. */
    if(cash)edge[0]=edge[1]=1;
    float scale=status_item==3?1.40f:y<60?0.8f:0.60f;
    float row=status_item==3?status_y:y<60?101:138;
    c->fpr[12].f=320;
    /* Same aspect as accepted clock: cash width0.60 / clock width0.80.
     * Avoid the previous0.60x1.0 stretch of the unchanged PriceDown glyph. */
    float scale_y=status_item==3?1.40f:cash?0.675f:0.9f;
    hle_gpu_bottom_view(1,scale,scale_y,280-320*scale,row-y*scale_y);
    hle_gpu_pixel_font(cash);
    fn_002a7020__guest(c);flush_fonts(c);
    hle_gpu_pixel_font(0);
    memcpy(edge,saved_edge,2);
    memcpy(align,saved,3);
    hle_gpu_bottom_view(status_item==3,1,1,0,0);
}

static void status_draw(R5900Ctx *c,void (*guest)(R5900Ctx *),
                        float sx,float sy,float anchor_x,float anchor_y)
{
    float x=(int32_t)c->r[5].w[0], y=(int32_t)c->r[6].w[0];
    flush_fonts(c);
    status_y=anchor_y;
    status_item=guest==fn_002a9f20__guest?2:
                guest==fn_002aa150__guest?3:
                guest==fn_002a9c60__guest?4:1;
    hle_gpu_bottom_view(1,sx,sy,anchor_x-x*sx,anchor_y-y*sy);
    guest(c);
    flush_fonts(c);
    hle_gpu_bottom_view(0,1,1,0,0);
    status_item=0;
}
/* PAL health bar right-aligns its variable width within 109 logical pixels.
 * Armour and breath are fixed 62-pixel bars; each keeps its original fill. */
HLE(002a9c60) { status_draw(c,fn_002a9c60__guest,62.0f/109,1,248,168); }
void fn_002b0d00(R5900Ctx *);
HLE(002a99e0) {
    uint32_t index=c->r[4].w[0],ped=0;
    if(index<2)memcpy(&ped,gptr(0x70a260+index*444,4),4);
    float armour=0;
    if(ped)memcpy(&armour,gptr(ped+1416,4),4);
    armour_drawn=0;
    status_draw(c,fn_002a99e0__guest,1,1,248,198);
    if(!armour_drawn && ped && armour<=1.0f) {
        /* Use the exact native bar renderer/flags used by live armour and
         * health, instead of a separately drawn rectangular placeholder. */
        R5900Ctx saved=*c;uint32_t sp=c->r[29].w[0]-32;
        c->r[29].d[0]=sp;
        uint8_t white[4]={255,255,255,82},black[4]={0,0,0,255};
        memcpy(gptr(sp+16,4),white,4);memcpy(gptr(sp+20,4),black,4);
        c->r[4].d[0]=62;c->r[5].d[0]=9;c->r[6].d[0]=c->r[7].d[0]=0;
        c->r[8].d[0]=1;c->r[9].d[0]=sp+16;c->r[10].d[0]=sp+20;
        c->fpr[12].f=248;c->fpr[13].f=198;c->fpr[14].f=100;
        status_item=1;status_y=198;
        empty_armour=1;fn_002b0d00(c);empty_armour=0;status_item=0;
        hle_gpu_bottom_view(0,1,1,0,0);*c=saved;
    }
}
HLE(002a9b40) {
    flush_fonts(c);
    hle_gpu_bottom_view(0,1,1,0,0);
    unsigned previous=status_item;status_item=5;
    /* Native PAL breath routine and DrawBarChart remain unchanged. Its
     * original right anchor is retained; move below the enlarged stars. */
    c->r[6].d[0]=88;
    fn_002a9b40__guest(c);
    flush_fonts(c);status_item=previous;
    hle_gpu_bottom_view(0,1,1,0,0);
}
HLE(002a9f20) { status_draw(c,fn_002a9f20__guest,60.0f/47,1,250,13); }
HLE(002aa150) { status_draw(c,fn_002aa150__guest,0.65f,0.65f,280,69); }

extern void fn_0026acf0__guest(R5900Ctx *);
extern void fn_0026dc00__guest(R5900Ctx *);
extern void fn_0026ed50__guest(R5900Ctx *);
extern void fn_002b0b60__guest(R5900Ctx *);
HLE(0026acf0)
{
    if(!radar_scope) {fn_0026acf0__guest(c);return;}
    SaRadarPoint p;
    void *data=gptr(c->r[4].w[0],sizeof p);
    memcpy(&p,data,sizeof p);
    c->fpr[0].f=sa_radar_limit(&p);
    memcpy(data,&p,sizeof p);
}
HLE(0026dc00)
{
    if(!radar_scope) {fn_0026dc00__guest(c);return;}
    SaRadarPoint in[4],out[8];
    memcpy(in,gptr(c->r[5].w[0],sizeof in),sizeof in);
    int n=sa_radar_clip(out,in);
    memcpy(gptr(c->r[4].w[0],n*sizeof *out),out,n*sizeof *out);
    c->r[2].d[0]=n;
}
HLE(0026ed50)
{
    if(!radar_scope) fn_0026ed50__guest(c);
}
HLE(002b0b60)
{
    /* Four quadrants of the original circular radar surround use this sprite.
     * Other sprites, including altitude and plane overlays, retain guest logic. */
    if(radar_scope && c->r[4].w[0]==0x007c340c) return;
    if(status_item==2) {
        float rect[4];memcpy(rect,gptr(c->r[5].w[0],sizeof rect),sizeof rect);
        /* CRect is left,bottom,right,top. Centre the actual SA canvas; LCS's
         * +9px transparent-margin correction does not apply to SA artwork. */
        float width=rect[2]-rect[0],height=rect[1]-rect[3];
        if(width>0 && height>0)
            hle_gpu_bottom_view(1,60/width,58/height,
                250-rect[0]*60/width,13-rect[3]*58/height);
    }
    fn_002b0b60__guest(c);
}
extern void fn_002b0d00__guest(R5900Ctx *);
HLE(002b0d00)
{
    if(status_item==4){
        health_width=c->r[4].w[0];health_height=c->r[5].w[0];
        for(int i=0;i<3;i++)health_flags[i]=c->r[6+i].w[0];
    }
    if(status_item==1 && status_y==198){
        armour_drawn=1;
        c->r[4].d[0]=health_width;c->r[5].d[0]=health_height;
        for(int i=0;i<3;i++)c->r[6+i].d[0]=health_flags[i];
    }
    float old_sx=bar_sx,old_sy=bar_sy,old_mid=bar_mid;
    if(status_item==1 || status_item==4) {
        float width=(float)c->r[4].w[0];
        if(width>0) {
            /* The health routine right-aligns a variable maximum-health bar.
             * Centre its actual bounds, retaining native fill and SA colours. */
            float y=c->fpr[13].f;
            /* LCS visible meter: 68px canvas * 40/64 useful pixels, 15px
             * tall. SA width is floor(109 * maxHealth / 200); keep that growth
             * up to 150%, without touching max/current health or fill. */
            float growth=(status_item==4||(status_item==1&&status_y==198))?fminf(1.5f,fmaxf(1.0f,width/54.0f)):1.0f;
            float display_width=42.5f*growth;
            float height=(float)c->r[5].w[0];
            float scale_y=height>0?15.0f/height:1.0f;
            bar_sx=display_width/width;bar_sy=scale_y;bar_mid=c->fpr[12].f+width/2;
            hle_gpu_bottom_view(1,display_width/width,scale_y,
                280-display_width/2-c->fpr[12].f*display_width/width,
                status_y-y*scale_y);
        }
    }
    /* Draw the native fill, then a single disjoint LCD frame. Native side
     * strips scaled narrower than the horizontal strips and left seams. */
    uint64_t frame_flag=c->r[8].d[0];
    int lcd_frame=(status_item==1 || status_item==4) && bar_sx>0 && frame_flag;
    float frame_width=c->r[4].w[0]*bar_sx;
    if(lcd_frame)c->r[8].d[0]=0;
    fn_002b0d00__guest(c);
    c->r[8].d[0]=frame_flag;
    if(lcd_frame){
        int left=(int)lroundf(280-frame_width*.5f),right=(int)lroundf(280+frame_width*.5f);
        int top=(int)lroundf(status_y),bottom=top+15,border=2;
        hle_gpu_bottom_view(1,1,1,0,0);
        hle_gpu_bottom_rect(left,top,right,top+border,0,0,0,255);
        hle_gpu_bottom_rect(left,bottom-border,right,bottom,0,0,0,255);
        hle_gpu_bottom_rect(left,top+border,left+border,bottom-border,0,0,0,255);
        hle_gpu_bottom_rect(right-border,top+border,right,bottom-border,0,0,0,255);
    }
    bar_sx=old_sx;bar_sy=old_sy;bar_mid=old_mid;
}

HLE(002b01a0)
{
    /* DrawHud invokes status before radar. Defer its two void status calls
     * until the guest HUD is finished, preserving each caller's registers.
     * Selected interactive minigames can restore missing lower-screen items. */
    extern void sa_ceiling_smoke_draw(void);
    sa_ceiling_smoke_draw();
    pending_info=pending_wanted=radar_drawn=0;
    ++hud_scope;
    fn_002b01a0__guest(c);
    if(sa_hud_gameplay_active(c->r[28].w[0])) {
        /* Leave all native display/camera/settings flags intact. The radar
         * wrapper still honours the configured radar-off mode. Missing
         * status is deferred to its usual lower-LCD composition below. */
        R5900Ctx saved=*c;
        if(!radar_drawn)fn_002ac960(c);
        *c=saved;
        if(!pending_info){info_ctx=saved;pending_info=1;}
    }
    --hud_scope;
    flush_fonts(c);
    /* Like VC's Self Control: finale title is independent of the native
     * radio display eligibility and therefore also works on foot. */
    extern void sa_bgm_draw(R5900Ctx*);
    hle_gpu_bottom_view(0,1,1,0,0);
    sa_bgm_draw(c);
    if(pending_info || pending_wanted) {
        hle_gpu_bottom_view(1,1,1,0,0);
        hle_gpu_bottom_rect(240,0,320,240,8,10,16,145);
        hle_gpu_bottom_rect(240,0,242,240,SA_THEME_R,SA_THEME_G,SA_THEME_B,210);
        hle_gpu_bottom_view(0,1,1,0,0);
        if(pending_info) fn_002ab500(&info_ctx);
        if(pending_wanted) fn_002aa4d0(&wanted_ctx);
    }
}

/* LCS draws its ghost frame once at alpha82. Native SA uses four overlapping
 * strips; trim vertical strips between the horizontal ones so corners blend
 * exactly once too. Keep health/active armour and the original colours/alpha. */
extern void fn_002b2290__guest(R5900Ctx *);
HLE(002b2290)
{
    if(!empty_armour && bar_sx<=0){fn_002b2290__guest(c);return;}
    unsigned char *colour=gptr(c->r[5].w[0],4);
    float *rect=gptr(c->r[4].w[0],16),saved[4];
    memcpy(saved,rect,sizeof saved);
    int side=!colour[0]&&!colour[1]&&!colour[2] &&
        fabsf(rect[2]-rect[0])<=2.001f && rect[1]-rect[3]>4;
    if(side){
        if(empty_armour){rect[3]+=2;rect[1]-=2;}
        /* Match the horizontal frame in LCD pixels at every maximum health.
         * The native 2px side shrank with the variable bar's X scale. */
        if(bar_sx>0){float edge=2*bar_sy/bar_sx;
            if((rect[0]+rect[2])/2<bar_mid)rect[0]=rect[2]-edge;
            else rect[2]=rect[0]+edge;
        }
    }
    fn_002b2290__guest(c);
    if(side)memcpy(rect,saved,sizeof saved);
}
