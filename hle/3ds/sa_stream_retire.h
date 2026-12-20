#ifndef SA_STREAM_RETIRE_H
#define SA_STREAM_RETIRE_H
/* SA native stream ring is below the first SFX bank (0x5010..0xd40f).
 * PAL BANKSLOT.DAT: slot0 offset0x5010, bytes0x8400; slot1 starts0xd410.
 * During READY, a retired old stream must not wander through the newly loaded
 * ring. Its ADSR is already stopped (or a completed release); keep all live
 * and newly keyed voices intact. This is a 3DS driver-lifecycle policy, not a
 * change to the SPU's general rule that even silent voices can raise IRQs. */
static inline unsigned sa_stream_retire_ready(Spu2*s,int state){
 if(state!=SNDD_TRK_READY)return 0;
 unsigned count=0;
 for(unsigned i=0;i<SPU2_VOICES;i++){
  Spu2Voice*v=&s->v[i];
  if(v->phase!=SPU2_ENV_STOPPED&&!(v->phase==SPU2_ENV_RELEASE&&v->env==0))continue;
  if(v->blk<0x5010||v->blk>=0xd410)continue;
  v->phase=SPU2_ENV_STOPPED;v->env=0;v->lsa=0x5000;v->lsa_written=1;
  spu2_set_position(s,i,0x5000);++count;
 }
 return count;
}
#endif
