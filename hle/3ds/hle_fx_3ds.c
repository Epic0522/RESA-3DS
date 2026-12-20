/* PAL FX manager 83f1e0: native systems +12, next +4, blueprint +8.
 * 3d6150 updates time +84 and wraps PLAYMODE2 before the emitter call.
 * Blueprint +12 length, +26 play mode; system +88 is camera distance
 * computed by native 339160 (sqrt), +80 pause, +82 fixed time.
 * Live particles update separately through 3d5470 and are never skipped. */
#include "hle.h"
#include "sa_fx_cycle.h"
#include <string.h>
#include <stdlib.h>
#define FX_SLOTS 512
static struct {uint32_t system,blueprint;SaFxCycle cycle;} states[FX_SLOTS];
static struct {uint32_t system;float distance;} ordered[FX_SLOTS];
static unsigned count,keep,pressure;
static uint32_t active[1024];
static uint64_t iteration=~0ull;
static double previous,slow,fast;
static int valid(uint32_t a,unsigned n){return a>=0x1000&&a<hle_ram_end&&n<=hle_ram_end-a;}
void hle_3ds_fx_created(uint32_t system){
 for(unsigned i=0;i<FX_SLOTS;i++)if(states[i].system==system)memset(&states[i],0,sizeof states[i]);
}
static int nearer(const void*a,const void*b){
 const typeof(ordered[0])*x=a,*y=b;
 if(x->distance!=y->distance)return x->distance<y->distance?-1:1;
 return x->system<y->system?-1:x->system!=y->system;
}
static void frame(R5900Ctx*c){
 if(iteration==hle_mainloop_iters)return;
 iteration=hle_mainloop_iters;
 double now=hle_host_seconds(),dt=previous?now-previous:0;previous=now;
 uint32_t gp=c->r[28].w[0];
 int restricted=gb(0x7005a0+104)||gb(gp+3980)||gb(gp+6572)||gb(gp+3424)||gw(gp+3384);
 if(restricted||dt<=0||dt>.25){slow=fast=0;}
 else if(dt>.048){slow+=dt;fast=0;if(slow>=.35){if(pressure<2)++pressure;slow=0;}}
 else if(dt<.044){fast+=dt;slow=0;if(fast>=1.0){if(pressure)--pressure;fast=0;}}
 else slow=fast=0;
 count=0;
 uint32_t node=gw(0x83f1e0+12);unsigned visited=0;
 while(node&&valid(node,124)&&visited<1024){
  active[visited++]=node;
  uint32_t bp=gw(node+8);float distance=u2f(gw(node+88));
  if(valid(bp,28)&&gb(bp+26)==2&&!gb(node+80)&&!gb(node+82)&&isfinite(distance)&&distance>=0&&distance<gh(bp+24)/256.0f){
   if(count==FX_SLOTS){count=0;break;} /* fail open; never steal live state */
   ordered[count].system=node;ordered[count++].distance=distance;
  }
  uint32_t next=gw(node+4);if(next==node){count=0;break;}node=next;
 }
 if(visited>=1024)count=0;
 qsort(ordered,count,sizeof ordered[0],nearer);
 keep=(count*(3-pressure)+2)/3;
 while(keep<count&&ordered[keep].distance<=12.0f)++keep;
 /* Remove only ended systems from the side table. No native state changes. */
 for(unsigned i=0;i<FX_SLOTS;i++)if(states[i].system){
  unsigned j=0;for(;j<visited;j++)if(active[j]==states[i].system)break;
  /* Offscreen/paused systems keep their cycle decision until seen again. */
  if((!node&&j==visited)||!valid(states[i].system,124)||gw(states[i].system+8)!=states[i].blueprint)memset(&states[i],0,sizeof states[i]);
 }
}
int hle_3ds_fx_emit(R5900Ctx*c,uint32_t system){
 frame(c);
 if(!valid(system,124))return 1;
 uint32_t bp=gw(system+8);
 /* One-shots, constant/hold systems, fixed/script time retain every emission.
  * Only native repeat systems with a real wrap can be stopped safely. */
 if(!valid(bp,28)||gb(bp+26)!=2||gb(system+82)||!(u2f(gw(bp+12))>0))return 1;
 unsigned rank=0;for(;rank<count;rank++)if(ordered[rank].system==system)break;
 int selected=rank>=count||rank<keep;
 unsigned slot=FX_SLOTS;
 for(unsigned i=0;i<FX_SLOTS;i++)if(states[i].system==system){slot=i;break;}
 if(slot==FX_SLOTS)for(unsigned i=0;i<FX_SLOTS;i++)if(!states[i].system){slot=i;states[i].system=system;states[i].blueprint=bp;break;}
 if(slot==FX_SLOTS)return 1;
 return sa_fx_cycle_emit(&states[slot].cycle,u2f(gw(system+84)),selected);
}
