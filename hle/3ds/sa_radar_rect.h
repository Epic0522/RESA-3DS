#ifndef SA_RADAR_RECT_H
#define SA_RADAR_RECT_H
#include <math.h>
typedef struct {float x,y;} SaRadarPoint;
static inline float sa_radar_limit(SaRadarPoint *p)
{
    float d=sqrtf(p->x*p->x+p->y*p->y);
    if(d>1) {
        float t=1e6f;
        if(p->x<0) t=fminf(t,(-11.0f/12)/p->x);
        if(p->x>0) t=fminf(t,(19.0f/12)/p->x);
        if(p->y!=0) t=fminf(t,(11.0f/12)/fabsf(p->y));
        p->x*=t;p->y*=t;
    }
    return d;
}
/* Convex radar tile clipped to full 320x240, with player at120,120. */
static inline int sa_radar_clip(SaRadarPoint out[8],const SaRadarPoint in[4])
{
    SaRadarPoint a[12],b[12];int n=4;
    for(int i=0;i<4;++i)a[i]=in[i];
    const float bounds[4]={-1,5.0f/3,-1,1};
    for(int side=0;side<4 && n;++side) {
        int count=0,axis=side/2;float bound=bounds[side];
        for(int i=0;i<n;++i) {
            SaRadarPoint p=a[i],q=a[(i+1)%n];
            float u=axis?p.y:p.x,v=axis?q.y:q.x;
            int pin=(side%2)?u<=bound:u>=bound;
            int qin=(side%2)?v<=bound:v>=bound;
            if(pin)b[count++]=p;
            if(pin!=qin) {float t=(bound-u)/(v-u);b[count++]=(SaRadarPoint){p.x+t*(q.x-p.x),p.y+t*(q.y-p.y)};}
        }
        n=count;for(int i=0;i<n;++i)a[i]=b[i];
    }
    for(int i=0;i<n;++i)out[i]=a[i];
    return n;
}
#endif
