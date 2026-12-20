/* Keep upstream buffer APIs; emit only changed descriptor registers. */
#define C3Di_BufInfoBind C3Di_BufInfoBindFull
#include "buffers.c"
#undef C3Di_BufInfoBind

static u32 sent_base, sent_buffers[36];
static int sent_valid;
/* Each new command batch starts conservatively with the complete state. */
void hle_c3d_buffer_reset(void) { sent_valid=0; }
void C3Di_BufInfoBind(C3D_BufInfo *info)
{
    const u32 *words=(const u32 *)info->buffers;
    u32 base=info->base_paddr>>3;
    if(!sent_valid || base!=sent_base) {
        GPUCMD_AddWrite(GPUREG_ATTRIBBUFFERS_LOC,base);
        sent_base=base;
    }
    unsigned first=0, end=36;
    if(sent_valid) {
        while(first<end && words[first]==sent_buffers[first]) ++first;
        while(end>first && words[end-1]==sent_buffers[end-1]) --end;
    }
    if(first<end) {
        GPUCMD_AddIncrementalWrites(GPUREG_ATTRIBBUFFER0_OFFSET+first,words+first,end-first);
        memcpy(sent_buffers+first,words+first,(end-first)*sizeof(u32));
    }
    sent_valid=1;
}
