/* PAL indoor radar: native live CJ-centred transform, dim map only. */
#include "hle.h"
#include "hle_gpu.h"
#include "sa_radar_hold.h"
#include <string.h>
#include <math.h>
static unsigned active,hidden,flash,drawn;
static uint32_t gp,old_transition;
static int16_t old_flash;
static int valid(uint32_t p,unsigned n){return p&&p<hle_ram_end&&n<=hle_ram_end-p;}
static void sprites(R5900Ctx*c)
{
    extern void fn_003c50f0(R5900Ctx*);
    R5900Ctx saved=*c;c->r[4].w[0]=0x836df0;fn_003c50f0(c);*c=saved;
}
int sa_radar_begin(R5900Ctx*c)
{
    if(gw(0x7005c8)==2)return 0; /* Explicit radar-off setting remains off. */
    gp=c->r[28].w[0];active=1;drawn=0;
    unsigned focus=gb(gp+2436);
    uint32_t ped=focus<2?gw(0x70a260+444*focus):0;
    old_transition=gw(gp+5160);
    old_flash=(int16_t)gh(gp+2828);
    flash=old_flash==8&&!(gw(gp+2376)&8);
    hidden=gw(gp+1912)||(valid(ped,48)&&gb(ped+47))||old_transition==1||old_transition==2;
    /* Only bypass display gates while rendering. Restore before game update. */
    if(old_transition==1||old_transition==2)sw_(gp+5160,0);
    if(old_flash==8)sh_(gp+2828,0);
    hle_gpu_radar_opacity(flash?1.0f/3:1);
    return 1;
}
void sa_radar_end(void)
{
    if(!active)return;
    hle_gpu_radar_opacity(1);
    sw_(gp+5160,old_transition);sh_(gp+2828,(uint16_t)old_flash);
    active=0;
}
extern void fn_0026f1e0__guest(R5900Ctx*);
HLE(0026f1e0)
{
    if(!active){fn_0026f1e0__guest(c);return;}
    /* DrawMap already computed the native moving origin, zoom and rotation.
     * Keep that same transform for tiles, CJ and every mission/icon overlay.
     * Freezing only the tiles let blips escape the240x240 interior map. */
    sprites(c);
    hle_gpu_radar_opacity(hidden||flash||gw(0x7005c8)==1?1.0f/3:1);
    fn_0026f1e0__guest(c);
    sprites(c);
    hle_gpu_radar_opacity(flash?1.0f/3:1);
    drawn=1;
}
extern void fn_00267d60__guest(R5900Ctx*);
HLE(00267d60)
{
    fn_00267d60__guest(c);
    if(active&&!drawn){
        /* Native DrawMap calculated current coordinates but skipped its map
         * tiles indoors / in blips-only mode. Keep those live calculations. */
        R5900Ctx saved=*c;fn_0026f1e0(c);*c=saved;
    }
}
