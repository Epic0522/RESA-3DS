#ifndef SA_FX_CYCLE_H
#define SA_FX_CYCLE_H
#include <math.h>
/* The decision is latched for the entire native loop, including its tail.
 * Existing systems start admitted; load changes cannot truncate their cycle. */
typedef struct {float last;unsigned initialized,admitted;} SaFxCycle;
static inline int sa_fx_cycle_emit(SaFxCycle*s,float time,int selected){
 if(!isfinite(time)||time<0)return 1;
 if(!s->initialized){s->initialized=1;s->admitted=1;}
 else if(time<s->last)s->admitted=!!selected;
 s->last=time;return s->admitted;
}
#endif
