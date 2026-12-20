#include "sa_texture_arena.h"
#include <string.h>
static unsigned order(const SaTexArena*a,unsigned ids[SA_TEX_SLOTS]){
 unsigned n=0;
 for(unsigned i=0;i<SA_TEX_SLOTS;i++)if(a->blocks[i].size){
  unsigned j=n++;
  while(j&&a->blocks[ids[j-1]].offset>a->blocks[i].offset){ids[j]=ids[j-1];--j;}
  ids[j]=i;
 }
 return n;
}
uint32_t sa_tex_find(const SaTexArena*a,uint32_t bytes){
 unsigned ids[SA_TEX_SLOTS],n=order(a,ids);uint32_t cursor=0;
 for(unsigned i=0;i<n;i++){
  SaTexBlock b=a->blocks[ids[i]];
  if(b.offset>=cursor&&bytes<=b.offset-cursor)return cursor;
  cursor=b.offset+b.size;
 }
 return cursor<=a->capacity&&bytes<=a->capacity-cursor?cursor:SA_TEX_NONE;
}
uint32_t sa_tex_compact(SaTexArena*a){
 unsigned ids[SA_TEX_SLOTS],n=order(a,ids);uint32_t cursor=0,moved=0;
 for(unsigned i=0;i<n;i++){
  SaTexBlock*b=&a->blocks[ids[i]];
  if(b->offset!=cursor){memmove(a->data+cursor,a->data+b->offset,b->size);b->offset=cursor;moved+=b->size;}
  cursor+=b->size;
 }
 return moved;
}
