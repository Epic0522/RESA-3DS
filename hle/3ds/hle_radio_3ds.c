/* All original station containers are installed. Preserve PAL selection,
 * preview, knob direction and OFF state as one native state machine. The
 * former Bounce/OFF remap made its preview disagree with the retune target. */
#include "hle.h"
#include "sa_bgm_3ds.h"
extern void fn_00565800__guest(R5900Ctx *);
extern void fn_00566490__guest(R5900Ctx *);
extern void fn_00566510__guest(R5900Ctx *);
extern void fn_005665d0__guest(R5900Ctx *);
extern void fn_00567980__guest(R5900Ctx *);
extern void fn_00566640__guest(R5900Ctx *);
HLE(00565800) { fn_00565800__guest(c); }
HLE(00566490) { fn_00566490__guest(c); }
HLE(00566510) { fn_00566510__guest(c); }
HLE(005665d0) { fn_005665d0__guest(c); }
HLE(00567980) { fn_00567980__guest(c); }
HLE(00566640) { if(!sa_bgm_locked())fn_00566640__guest(c); }

/* Explicit radio callsites supply provenance. Guest RA is not part of the
 * original callee's live inputs, so translated calls need not publish it. */
extern void fn_00558ab0__guest(R5900Ctx*);
HLE(00558ab0){fn_00558ab0__guest(c);}
void sa_bgm_radio_channel(R5900Ctx*c){
 if(sa_bgm_locked()){
  if(c->r[6].w[0]==2)sa_bgm_gain(c->fpr[12].f);
  uint32_t saved=c->fpr[12].u;c->fpr[12].f=-103;
  fn_00558ab0__guest(c);c->fpr[12].u=saved;
 }else fn_00558ab0__guest(c);
}
