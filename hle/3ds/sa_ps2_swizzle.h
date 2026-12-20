#ifndef SA_PS2_SWIZZLE_H
#define SA_PS2_SWIZZLE_H
#include <stdint.h>
/* PS2 PSMT8 byte / PSMT4 nibble addressing, factored without changing the
 * original OR operations (including odd source strides). Called on guest CPU. */
static inline const uint16_t *sa_swizzle_columns(unsigned y)
{
 static uint16_t columns[2][2048];static int ready;
 if(!ready){for(unsigned p=0;p<2;p++)for(unsigned x=0;x<2048;x++){
  unsigned xx=x^(p<<2),nx=(xx&7)|((x>>1)&~7u);
  columns[p][x]=(uint16_t)((nx<<2)|(((x>>3)&1)<<1));
 }ready=1;}
 return columns[((y>>1)^(y>>2))&1];
}
static inline uint32_t sa_swizzle_row(unsigned y,unsigned width)
{return ((y>>1)&1)|(((y&1)|((y>>1)&~1u))*2*width);}
#endif
