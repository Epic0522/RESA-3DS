#ifndef SA_FX_BUDGET_H
#define SA_FX_BUDGET_H
#include <stdint.h>
/* Budget decisions belong to complete emitter cycles, never live cards. */
static inline unsigned sa_fx_alpha(uint32_t colour,int vertex_alpha,int source_blend)
{return vertex_alpha&&source_blend==5 ? colour>>24 : 255;}
#endif
