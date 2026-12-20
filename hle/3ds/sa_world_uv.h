#ifndef SA_WORLD_UV_H
#define SA_WORLD_UV_H
/* Original unsigned UV16, recentered into PICA SHORT -> PSP texture scale/base
 * (including the removed32768 bias) -> PICA padded/flipped UV.
 * Keeping this affine transform in uniforms lets materials share vertices. */
static inline void sa_world_uv16_adjust(float uv[4],const float transform[3])
{
    uv[2]=uv[0]*transform[1];uv[3]+=uv[1]*transform[2];
    uv[0]*=transform[0];uv[1]*=transform[0];
}
#endif
