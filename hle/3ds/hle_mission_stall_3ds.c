/* PAL SWEET1 diagnostic: observe slow native commands, never change script flow.
 * No clock reads for other scripts, no per-frame logging or resource writes. */
#include "hle.h"
#include "hle_hitch.h"
#ifdef HLE_3DS
#include "sa_bgm_3ds.h"
#endif
#include <string.h>
#ifdef HLE_3DS
#include <3ds.h>
#include "sa_finale_exit_trace.h"
#include "sa_lowrider.h"
#include "sa_hud_3ds.h"
extern int sa_pad_menu_active(void);
static uint32_t lowrider_script;
static uint64_t lowrider_seen;
int sa_lowrider_active(void)
{
 if(!lowrider_script || hle_mainloop_iters-lowrider_seen>=8 || sa_pad_menu_active())return 0;
 /* PAL CRunningScript locals begin at +60. LOWGAME state 1 loads the
  * beat track, state 2 accepts input, and state 3 starts cleanup. */
 unsigned stage=gw(lowrider_script+60+13*4);
 return stage==1 || stage==2;
}
static void lowrider_command(uint32_t script)
{
 if((gb(script+8)|32)!='l')return;
 static const char name[]="lowgame";
 for(unsigned i=0;i<7;++i)if((gb(script+8+i)|32)!=name[i])return;
 lowrider_script=script;lowrider_seen=hle_mainloop_iters;
 uint32_t ip=gw(script+20);
 if(gh(ip)==0x004e)lowrider_script=0;
}

/* PAL DANCE locals 6/7 select the rhythm-play loop (1/1).
 * DSKOOL/BSKOOL use native SET_PLAYER_CONTROL to enter/leave real tests.
 * Their menus, demonstrations and result cameras keep the original HUD. */
static struct {
 const char *name;
 uint32_t script;
 uint64_t seen;
 int control;
} hud_games[]={{"dance",0,0,0},{"dskool",0,0,0},{"bskool",0,0,0}};

void sa_hud_command(uint32_t script)
{
 unsigned first=gb(script+8)|32;
 if(first!='d' && first!='b')return;
 for(unsigned i=0;i<3;++i) {
  unsigned n=0;
  while(hud_games[i].name[n] && (gb(script+8+n)|32)==hud_games[i].name[n])++n;
  if(hud_games[i].name[n] || gb(script+8+n))continue;
  uint32_t ip=gw(script+20);
  unsigned opcode=gh(ip)&0x7fff;
  if(hud_games[i].script!=script || opcode==0x03a4)hud_games[i].control=0;
  hud_games[i].script=script;hud_games[i].seen=hle_mainloop_iters;
  /* Audited native encoding: global PLAYER_CHAR, immediate bool. */
  if(opcode==0x01b4 && gb(ip+2)==2 && gh(ip+3)==0x18 && gb(ip+5)==4)
   hud_games[i].control=gb(ip+6)!=0;
  if(opcode==0x004e)hud_games[i].script=0;
  return;
 }
}

int sa_dance_active(void)
{
 uint32_t script=hud_games[0].script;
 if(!script || hle_mainloop_iters-hud_games[0].seen>=8 || sa_pad_menu_active())return 0;
 /* CRunningScript's mission-local bank follows the native +220 selector. */
 uint32_t locals=gb(script+220)?0x6f4720:script+60;
 return gw(locals+6*4)==1 && gw(locals+7*4)==1;
}

int sa_hud_gameplay_active(uint32_t gp)
{
 /* Cutscene.pm sets +3980 for the whole loaded-cutscene lifetime, then
  * clears it on teardown. Opaque fades/loading and pause also stay hidden. */
 if(sa_pad_menu_active() || gb(gp+3980) || gb(gp+6572) || gb(gp+6604)==255)return 0;
 if(sa_lowrider_active() || sa_dance_active())return 1;
 for(unsigned i=1;i<3;++i) {
  uint32_t script=hud_games[i].script;
  if(!script || hle_mainloop_iters-hud_games[i].seen>=8)continue;
  if(hud_games[i].control && !gb(0x700000-3635))return 1;
 }
 return 0;
}
static SaExitTrace finale_exit_trace;
void sa_finale_exit_dump(FILE *f){sa_exit_trace_dump(&finale_exit_trace,f);}
#endif
extern void fn_001fa8d0__guest(R5900Ctx *);
#ifdef HLE_3DS
extern int hle_pz_on;
#endif
#ifdef HLE_3DS
/* Native finale presentation state; no debug mission launches or seeks. */
static int ceiling_smoke;
static uint64_t smoke_seen;
int sa_finale_smoke_visible(void){return ceiling_smoke && hle_mainloop_iters-smoke_seen<8;}
static void finale_commands(R5900Ctx*c,uint32_t script)
{
 if((gb(script+8)|32)!='f')return;
 uint32_t base=gw(script+16),ip=gw(script+20),offset=ip-base;
 int b=!memcmp(gptr(script+8,7),"finaleb",7)||!memcmp(gptr(script+8,7),"FINALEB",7);
 int f=!memcmp(gptr(script+8,7),"finalec",7)||!memcmp(gptr(script+8,7),"FINALEC",7);
 if(f && offset>=43+41000){
  uint32_t op=gb(ip)|(gb(ip+1)<<8);
  sa_exit_trace_push(&finale_exit_trace,script,offset-43,op,hle_mainloop_iters);
 }
 if(b){smoke_seen=hle_mainloop_iters;if(offset==43+4712)ceiling_smoke=1;
  if(offset==43+14207 || offset>=43+18787)ceiling_smoke=0;}
 /* Retain the existing credits skip button behavior. It only selects the
  * original credits cleanup block; it never launches or skips a mission. */
 static uint64_t key_frame;static unsigned edge,credits_keys;
 if(key_frame!=hle_mainloop_iters){key_frame=hle_mainloop_iters;
  unsigned keys=hidKeysHeld()&(KEY_A|KEY_B|KEY_START);edge=keys&~credits_keys;credits_keys=keys;}
 if(f&&offset>=43+41566&&offset<=43+56602&&edge){sw_(script+20,base+43+56609);edge=0;}
 (void)c;
}
#endif

#if defined(HLE_3DS) && defined(SA_MISSION_QA)
#include "qa/runner.h"
#endif

HLE(001fa8d0)
{
#ifdef HLE_3DS
#ifdef SA_MISSION_QA
    qa_before(c);
    if(qa.thread && c->r[4].w[0]==qa.thread && qa.at==45 && gh(gw(qa.thread+20))==0x004e){
        fn_001fa8d0__guest(c);
        qa_end();
        return;
    }
#endif
    sa_bgm_command(c,c->r[4].w[0]);
    lowrider_command(c->r[4].w[0]);
    sa_hud_command(c->r[4].w[0]);
    finale_commands(c,c->r[4].w[0]);
    /* Release play has no diagnostic output. Avoid per-command string/clock
     * work for all world and mission scripts when profiling is disabled. */
    if(!hle_pz_on){fn_001fa8d0__guest(c);return;}
#endif
    uint32_t script=c->r[4].w[0];
    static const char mission[]="sweet1";
    int match=1;
    for(unsigned i=0;i<6;i++)if((gb(script+8+i)|32)!=(unsigned char)mission[i]){match=0;break;}
    if(!match){fn_001fa8d0__guest(c);return;}
    uint32_t ip=gw(script+20),base=gw(script+16);
    unsigned opcode=gb(ip)|((unsigned)gb(ip+1)<<8);
    uint64_t start=hle_hitch_now_us();
    fn_001fa8d0__guest(c);
    uint64_t elapsed=hle_hitch_now_us()-start;
    static unsigned reports;
    if(elapsed>=100000 && reports<16){
        ++reports;
        LOG("Slow SWEET1 command: iteration %llu ip=%08x base=%08x offset=%u opcode=%04x %llu us next=%08x\n",
            (unsigned long long)hle_hitch_it_n,(unsigned)ip,(unsigned)base,
            (unsigned)(ip-base),opcode,(unsigned long long)elapsed,(unsigned)gw(script+20));
    }
}

