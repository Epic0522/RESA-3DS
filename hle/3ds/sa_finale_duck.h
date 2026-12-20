#ifndef SA_FINALE_DUCK_H
#define SA_FINALE_DUCK_H
#include <math.h>
/* PAL 005669f0: music base -4dB; cinematic reduction -12dB.
 * Keep that ceiling over each complete scripted exchange, including gaps.
 * Native stronger attenuation/mutes still win. Recovery uses the native
 * 50-update ramp, rather than restarting a ramp between individual lines. */
typedef struct { int group,tail,waiting; float ceiling; } SaFinaleDuck;
static inline void sa_finale_duck_reset(SaFinaleDuck *d)
{ d->group=d->tail=d->waiting=0;d->ceiling=0; }
static inline void sa_finale_duck_event(SaFinaleDuck *d,unsigned off)
{
 if(off==13866 || off==14086){d->group=1;d->tail=d->waiting=0;d->ceiling=-16;}
 if(off==21260){d->group=2;d->tail=d->waiting=0;d->ceiling=-16;}
 /* First exchange: ROT4_MC, seat-switch camera/animation and ROT4_ME.
  * At control return its dialogue scheduling block (bf <13) finishes.
  * Any voice still sounding retains its native attenuation below. */
 if(off==16057 && d->group==1){d->group=0;d->waiting=1;}
 /* Second exchange continues after camera/control return at 32383.
  * ROT4_RD is the last line; 57026 is reached only after the native
  * HAS_MISSION_AUDIO_FINISHED branch succeeds. At chase stage8 the
  * script stops scheduling this exchange even if distance skipped lines. */
 if(off==36942 && d->group==2)d->tail=1;
 if(d->group==2 && ((off==57026 && d->tail) || off==34677)){d->group=0;d->waiting=1;}
}
static inline float sa_finale_duck_gain(SaFinaleDuck *d,float db)
{
 /* Control/route progress can end a scheduling block while its last voice
  * still plays. Keep the ceiling until native speech gain has recovered. */
 if(d->group || (d->waiting && db < -4))return fminf(db,d->ceiling);
 d->waiting=0;
 if(d->ceiling < -4){d->ceiling=fminf(-4,d->ceiling+12.f/50.f);return fminf(db,d->ceiling);}
 return db;
}
#endif
