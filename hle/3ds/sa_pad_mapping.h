#ifndef SA_PAD_MAPPING_H
#define SA_PAD_MAPPING_H
#include <stdint.h>
/* Input uses the existing positional PS2 mask from HID. Preserve shoulders,
 * sticks, touch and d-pad; map physical ABXY to the trilogy's action layout. */
typedef struct {uint16_t blocked;int menu;} SaPadMode;
static inline uint16_t sa_pad_remap(uint16_t positional,int menu)
{
    uint16_t out=positional&0x0fffu;
    if(positional&(1u<<13))out|=1u<<14; /* physical A -> Cross / confirm */
    if(positional&(1u<<14))out|=1u<<(menu?12:15); /* B -> jump/brake or back */
    if(positional&(1u<<12))out|=1u<<13; /* physical X -> Circle / attack */
    if(positional&(1u<<15))out|=1u<<(menu?15:12); /* Y -> enter/exit */
    return out;
}
static inline uint16_t sa_pad_update(SaPadMode*s,uint16_t positional,int menu)
{
    menu=menu!=0;
    if(menu!=s->menu){s->blocked=positional&0xf000u;s->menu=menu;}
    s->blocked&=positional;
    return sa_pad_remap(positional&~s->blocked,menu);
}
#endif
