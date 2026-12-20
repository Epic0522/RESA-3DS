#ifndef SA_TEXTURE_ARENA_H
#define SA_TEXTURE_ARENA_H
#include <stdint.h>
#define SA_TEX_SLOTS 512
#define SA_TEX_NONE UINT32_MAX
typedef struct {uint32_t offset,size;} SaTexBlock;
typedef struct {uint8_t *data;uint32_t capacity;SaTexBlock blocks[SA_TEX_SLOTS];} SaTexArena;
uint32_t sa_tex_find(const SaTexArena*,uint32_t bytes);
/* Caller must finish GPU reads before moving blocks. Updates every offset. */
uint32_t sa_tex_compact(SaTexArena*);
#endif
