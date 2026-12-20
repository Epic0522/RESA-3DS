/* Instrument the pinned context implementation without modifying the shared
 * library. Only the existing one-in-sixteen draw sample reads the timer. */
#include "internal.h"
#include <c3d/uniforms.h>
int hle_c3d_context_sampling;
static uint64_t context_part_ticks[7];
void hle_c3d_context_parts(uint64_t out[7])
{
    memcpy(out,context_part_ticks,sizeof context_part_ticks);
    memset(context_part_ticks,0,sizeof context_part_ticks);
}
#define SAMPLE_PART(part, call) do { \
    if(hle_c3d_context_sampling) { \
        uint64_t begin=svcGetSystemTick(); \
        call; context_part_ticks[part]+=svcGetSystemTick()-begin; \
    } else { call; } \
} while(0)
#define shaderProgramConfigure(...) SAMPLE_PART(0,(shaderProgramConfigure)(__VA_ARGS__))
#define C3Di_AttrInfoBind(...) SAMPLE_PART(1,(C3Di_AttrInfoBind)(__VA_ARGS__))
#define C3Di_BufInfoBind(...) SAMPLE_PART(2,(C3Di_BufInfoBind)(__VA_ARGS__))
#define C3Di_EffectBind(...) SAMPLE_PART(3,(C3Di_EffectBind)(__VA_ARGS__))
#define C3Di_SetTex(...) SAMPLE_PART(4,(C3Di_SetTex)(__VA_ARGS__))
#define C3Di_UpdateTexEnv(...) SAMPLE_PART(5,(C3Di_UpdateTexEnv)(__VA_ARGS__))
#define C3D_UpdateUniforms(...) SAMPLE_PART(6,(C3D_UpdateUniforms)(__VA_ARGS__))
#include "base.c"
