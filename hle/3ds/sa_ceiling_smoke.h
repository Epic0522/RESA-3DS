#ifndef SA_CEILING_SMOKE_H
#define SA_CEILING_SMOKE_H
#include <math.h>
#include <stdint.h>
/* Original TEARGAS colour, rotation range and fade. Birth size is 2/3 of
 * final size. Positions and axes are in LCD space, with no camera input. */
typedef struct{float x,y,size,angle;uint8_t shade,alpha;}SaCeilingPuff;
#define SA_CEILING_PUFFS 48
static inline uint32_t sa_smoke_seed(uint32_t x){x^=x>>16;x*=0x7feb352d;x^=x>>15;return x;}
static inline void sa_ceiling_puffs(float seconds,SaCeilingPuff out[SA_CEILING_PUFFS]){
 for(unsigned i=0;i<SA_CEILING_PUFFS;i++){
  unsigned column=i/8;float clock=seconds/1.5f+(i%8)/8.f+column*.137f;
  unsigned cycle=(unsigned)floorf(clock);float age=clock-floorf(clock);
  uint32_t seed=sa_smoke_seed(i*331u+cycle*7919u+71u);
  float final=180+(seed%31),birth=final*(2.f/3.f);
  float ramp=fminf(1,age/.07f);ramp=ramp*ramp*(3-2*ramp);
  out[i]=(SaCeilingPuff){
   .x=-12.f+column*84.f+(float)((seed>>8)%25)-12,
   .y=42+(float)((seed>>16)%25)-12-age*14,
   .size=birth+(final-birth)*age,
   .angle=((seed%360)+((seed&1)?1.f:-1.f)*(30+(seed>>24)%61)*age*1.5f)*.01745329252f,
   .shade=(uint8_t)((64+64*age)*0.60f),.alpha=(uint8_t)(255*(1-age)*ramp)};
 }
}
typedef struct {float yaw,pitch,x,y,time;int valid;} SaSmokeSway;
static inline void sa_ceiling_sway(SaSmokeSway*s,float time,float yaw,float pitch,SaCeilingPuff*p){
 float dt=time-s->time;
 if(!s->valid || dt<=0 || dt>.25f){*s=(SaSmokeSway){.yaw=yaw,.pitch=pitch,.time=time,.valid=1};return;}
 float dy=remainderf(yaw-s->yaw,6.283185307f),dp=pitch-s->pitch;
 float decay=expf(-4.f*dt);
 s->x=fmaxf(-24,fminf(24,s->x*decay-dy*55));
 s->y=fmaxf(-10,fminf(10,s->y*decay+dp*30));
 s->yaw=yaw;s->pitch=pitch;s->time=time;
 for(unsigned i=0;i<SA_CEILING_PUFFS;i++){p[i].x+=s->x;p[i].y+=s->y;p[i].angle+=s->x*.002f;}
}
#endif
