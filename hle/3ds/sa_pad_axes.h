#ifndef SA_PAD_AXES_H
#define SA_PAD_AXES_H
#include <math.h>
/* Trilogy radial deadzones, before native PS2 pad decoding. SA additionally
 * needs left gain so cardinal and diagonal full pushes reach jogging input. */
static inline void sa_pad_radial(float*x,float*y,float deadzone)
{
    float magnitude=sqrtf((*x)*(*x)+(*y)*(*y));
    if(magnitude<=deadzone){*x=*y=0;return;}
    if(magnitude>1){*x/=magnitude;*y/=magnitude;magnitude=1;}
    float scale=(magnitude-deadzone)/((1-deadzone)*magnitude);
    *x*=scale;*y*=scale;
}
static inline void sa_pad_stick(int dx,int dy,int camera,float*x,float*y)
{
    float divisor=camera?140:156;
    *x=fmaxf(-1,fminf(1,dx/divisor));*y=fmaxf(-1,fminf(1,dy/divisor));
    sa_pad_radial(x,y,camera?.18f:.14f);
    float gain=camera?2.3f:1.45f;
    *x=fmaxf(-1,fminf(1,*x*gain));*y=fmaxf(-1,fminf(1,*y*gain));
}
#endif
