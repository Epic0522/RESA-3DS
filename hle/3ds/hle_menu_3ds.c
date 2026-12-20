/* Stock PAL boot/autoload/pause restored. Only insert movies after logo fade. */
#include "hle.h"
#include "sa_boot_3ds.h"
#include "sa_bgm_3ds.h"
static uint32_t loading_gp;
static int intro_done,waiting_logo,logo_presented,map_enabled;
int sa_pad_menu_active(void){return gb(0x7005a0+104)!=0;}
extern void fn_00592c70__guest(R5900Ctx *);
int sa_loading_map_active(void){return map_enabled;}
void sa_boot_world_presented(void){if(!loading_gp||!gb(loading_gp+6572))map_enabled=0;}
int sa_pause_bottom_hold(void){return !map_enabled&&gb(0x7005a0+104);}

void sa_boot_frame_presented(void){
 if(waiting_logo && !gb(loading_gp+6588) && gb(loading_gp+6604)==255
    && !gb(loading_gp+6596) && !gb(loading_gp+6600)
    && gw(loading_gp-9312)==0)logo_presented=1;
}
HLE(00592c70)
{
 int startup=c->r[4].w[0]!=0;
 fn_00592c70__guest(c);
 loading_gp=c->r[28].w[0];
 if(!startup||intro_done){map_enabled=1;return;}
 intro_done=1;
 /* GP+6588 fading; +6604 alpha. Block the main guest thread so only the
  * loading thread animates the original logo, before core/world loading. */
 waiting_logo=1;unsigned frames=0;
 do {hle_wait_vsync();++frames;}
 while(frames<600 && !logo_presented);
 waiting_logo=0;
 LOG("Startup OP: logo fade gate after %u PAL VBlanks, alpha=%u fading=%u\n",frames,gb(loading_gp+6604),gb(loading_gp+6588));
 if(!logo_presented){LOG("Startup OP: logo fade timed out; preserving native loading\n");map_enabled=1;return;}
 hle_gpu_movie_wait();
 uint64_t before=hle_plat_pace_now_us();
 sa_play_startup_movies();
 map_enabled=1;
 hle_plat_pace_adjust(hle_plat_pace_now_us()-before);
 /* No guest scheduling occurs during the movies: native fade timers and
  * loading state stay frozen. The caller now continues stock initialization. */
}

/* Keep native menu textures resident across ordinary pause/resume, as in LCS.
 * Restart/load/shutdown still take the original destruction path. */
extern void fn_002339c0__guest(R5900Ctx *);
HLE(002339c0)
{
 uint32_t menu=c->r[4].w[0];
 if(hle_mainloop_iters && !gb(menu+105) && !gb(menu+108) && !hle_exit_requested){
  sb_(menu+374,0);return;
 }
 fn_002339c0__guest(c);
}

/* Load the unchanged native menu art during world loading, not at the first
 * pause. The stock loaded flag prevents duplicate loads. */
extern void fn_00242bf0__guest(R5900Ctx *);
extern void fn_002337e0(R5900Ctx *);
HLE(00242bf0)
{
 sa_bgm_reset();
 fn_00242bf0__guest(c);
 if(!gb(0x7005a0+368)){
  R5900Ctx saved=*c;c->r[4].d[0]=0x7005a0;
  fn_002337e0(c);*c=saved;
  LOG("Native pause textures warmed during world loading\n");
 }
}

