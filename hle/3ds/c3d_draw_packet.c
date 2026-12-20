/* Reuse the pinned Citro3D implementation for non-triangle draws. The fast
 * path emits the exact same register stream, like PSP cached draw lists. */
#define C3D_DrawElements C3Di_DrawElementsFallback
#include "drawElements.c"
#undef C3D_DrawElements

/* FrameSplit publishes an immutable command region; start it without ending
 * the frame or linking any display transfer. The caller joins/stops this
 * queue before stock FrameEnd arms LCD swaps. */
void hle_c3d_run_queue(void)
{
    gxCmdQueueRun(&C3Di_GetContext()->gxQueue);
}

/* Sample one in sixteen indexed draws; separate state serialization from the
 * small draw packet. Values are diagnostic estimates, not GPU execution time. */
extern int hle_pz_on;
extern int hle_c3d_context_sampling;
static unsigned sample_serial, sample_count;
static uint64_t sample_context, sample_packet;
void hle_c3d_draw_sample(uint64_t *context, uint64_t *packet, unsigned *count)
{
    *context=sample_context; *packet=sample_packet; *count=sample_count;
    sample_context=sample_packet=0; sample_count=0;
}

void C3D_DrawElements(GPU_Primitive_t primitive, int count, int type, const void *indices)
{
    if(primitive!=GPU_TRIANGLES) {
        C3Di_DrawElementsFallback(primitive,count,type,indices);
        return;
    }
    C3D_Context *ctx=C3Di_GetContext();
    u32 pa=osConvertVirtToPhys(indices), base=ctx->bufInfo.base_paddr;
    if(pa<base) return;
    int sample=hle_pz_on && ((sample_serial++ & 15)==0);
    uint64_t t0=sample ? svcGetSystemTick() : 0;
    hle_c3d_context_sampling=sample;
    C3Di_UpdateContext();
    hle_c3d_context_sampling=0;
    uint64_t t1=sample ? svcGetSystemTick() : 0;
    static const u32 packet[]={
        GPU_GEOMETRY_PRIM, GPUCMD_HEADER(0,2,GPUREG_PRIMITIVE_CONFIG),
        1, GPUCMD_HEADER(0,15,GPUREG_RESTART_PRIMITIVE),
        0, GPUCMD_HEADER(0,15,GPUREG_INDEXBUFFER_CONFIG),
        0, GPUCMD_HEADER(0,15,GPUREG_NUMVERTICES),
        0, GPUCMD_HEADER(0,15,GPUREG_VERTEX_OFFSET),
        0x100, GPUCMD_HEADER(0,2,GPUREG_GEOSTAGE_CONFIG),
        0x100, GPUCMD_HEADER(0,2,GPUREG_GEOSTAGE_CONFIG2),
        0, GPUCMD_HEADER(0,1,GPUREG_START_DRAW_FUNC0),
        1, GPUCMD_HEADER(0,15,GPUREG_DRAWELEMENTS),
        1, GPUCMD_HEADER(0,1,GPUREG_START_DRAW_FUNC0),
        0, GPUCMD_HEADER(0,2,GPUREG_GEOSTAGE_CONFIG),
        0, GPUCMD_HEADER(0,2,GPUREG_GEOSTAGE_CONFIG2),
        1, GPUCMD_HEADER(0,15,GPUREG_VTX_FUNC),
        0, GPUCMD_HEADER(0,8,GPUREG_PRIMITIVE_CONFIG),
        0, GPUCMD_HEADER(0,8,GPUREG_PRIMITIVE_CONFIG),
    };
    const u32 words=sizeof packet/sizeof packet[0];
    /* Raw append has no bounds check in libctru. Preserve the checked API's
       panic behavior before writing, including an already-invalid offset. */
    if(!gpuCmdBuf || gpuCmdBufOffset>gpuCmdBufSize || words>gpuCmdBufSize-gpuCmdBufOffset) {
        svcBreak(USERBREAK_PANIC);
        return;
    }
    u32 start=gpuCmdBufOffset;
    GPUCMD_AddRawCommands(packet,words);
    gpuCmdBuf[start+4]=(pa-base)|((u32)type<<31);
    gpuCmdBuf[start+6]=(u32)count;
    ctx->flags|=C3DiF_DrawUsed;
    if(sample) { sample_context+=t1-t0; sample_packet+=svcGetSystemTick()-t1; ++sample_count; }
}
