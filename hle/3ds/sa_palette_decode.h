#ifndef SA_PALETTE_DECODE_H
#define SA_PALETTE_DECODE_H
#include <stdint.h>
#include "sa_ps2_swizzle.h"
/* The decoded output and palette are word aligned. Preserve every RGBA byte,
 * including index-zero fallback for incomplete GIF images. Split PAL4/PAL8
 * outside the pixel loop and store one complete native word per texel. */
static inline void sa_palette_decode(uint32_t*out,const uint8_t*src,uint32_t bytes,
    const uint32_t*clut,unsigned w,unsigned h,unsigned entries)
{
 unsigned stride=entries==256?(w>16?w:16):(w>32?w:32);
 if(entries==256){
  for(unsigned y=0;y<h;++y){
   const uint16_t*col=sa_swizzle_columns(y);uint32_t row=sa_swizzle_row(y,stride);
   for(unsigned x=0;x<w;++x){uint32_t a=row|col[x];*out++=clut[a<bytes?src[a]:0];}
  }
 }else{
  for(unsigned y=0;y<h;++y){
   const uint16_t*col=sa_swizzle_columns(y);uint32_t row=sa_swizzle_row(y,stride);
   for(unsigned x=0;x<w;++x){
    uint32_t a=row|col[x],b=a>>1,index=b<bytes?(src[b]>>((a&1)*4))&15:0;
    *out++=clut[index];
   }
  }
 }
}
#endif
