#include <3ds.h>
#include <string.h>
#include "hle.h"
#include "sa_boot_3ds.h"
#include "sa_cheats_data.h"
static int requested;
void sa_cheats_request(void){requested=1;}
extern void fn_0059db40(R5900Ctx*);
void sa_cheats_tick(R5900Ctx*c)
{
 if(!requested)return;requested=0;
 uint32_t gp=c->r[28].w[0];
 if(!hle_mainloop_iters||gb(0x7005a0+104)||gb(gp+3976)||sa_loading_map_active())return;
 hle_gpu_movie_wait();
 uint64_t before=hle_plat_pace_now_us();
 char text[30];const char*hint="Enter cheat code";
 for(;;){
  SwkbdState keyboard;swkbdInit(&keyboard,SWKBD_TYPE_QWERTY,2,29);
  swkbdSetHintText(&keyboard,hint);
  swkbdSetValidation(&keyboard,SWKBD_NOTEMPTY_NOTBLANK,0,0);
  SwkbdButton pressed=swkbdInputText(&keyboard,text,sizeof text);sa_system_apt_finish();
  if(pressed!=SWKBD_BUTTON_CONFIRM)break;
  char normalized[64];unsigned at=0;
  for(unsigned i=0;text[i]&&at<63;++i){unsigned ch=(unsigned char)text[i];
   if(ch==' '||ch=='\t'||ch=='\n')continue;
   if(ch>='a'&&ch<='z')ch-=32;normalized[at++]=ch;}
  normalized[at]=0;
  unsigned i=0;for(;i<sizeof sa_cheats/sizeof *sa_cheats;++i)if(!strcmp(normalized,sa_cheats[i].alias))break;
  if(i==sizeof sa_cheats/sizeof *sa_cheats){hint="Unknown / unavailable PC cheat. Try again.";continue;}
  R5900Ctx saved=*c;
  /* Keep native toggles, help text, cheat stats and mission effects. Do not
   * inject gamepad events or call PC function addresses. */
  sb_(0x890000-7200,0);
  for(const char*p=sa_cheats[i].sequence;*p;++p){c->r[4].d[0]=(unsigned char)*p;fn_0059db40(c);*c=saved;}
  LOG("PC cheat alias %s -> PAL native entry %u\n",normalized,sa_cheats[i].index);
  break;
 }
 hle_plat_pace_adjust(hle_plat_pace_now_us()-before);
}
