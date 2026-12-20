#ifndef SA_RETICLE_PIXELS_H
#define SA_RETICLE_PIXELS_H
#include <stdint.h>
/* Conservative texel coverage when reducing the original thin HUD artwork.
 * A source stroke survives as one LCD pixel; no blur and no invented glyph. */
static inline void sa_reticle_reduce(uint8_t*dst,unsigned w,unsigned h,const uint8_t*src,unsigned sw,unsigned sh){
 for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
  unsigned x0=x*sw/w,x1=((x+1)*sw+w-1)/w,y0=y*sh/h,y1=((y+1)*sh+h-1)/h;
  unsigned best=0,alpha=0;const uint8_t*colour=src+(y0*sw+x0)*4;
  for(unsigned sy=y0;sy<y1&&sy<sh;sy++)for(unsigned sx=x0;sx<x1&&sx<sw;sx++){
   const uint8_t*p=src+(sy*sw+sx)*4;unsigned light=(p[0]+p[1]+p[2])*p[3];
   if(p[3]>alpha){alpha=p[3];}if(light>best){best=light;colour=p;}
  }
  uint8_t*p=dst+(y*w+x)*4;p[0]=colour[0];p[1]=colour[1];p[2]=colour[2];p[3]=alpha;
 }
}
#endif
