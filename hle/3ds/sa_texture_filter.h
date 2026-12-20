#ifndef SA_TEXTURE_FILTER_H
#define SA_TEXTURE_FILTER_H
/* RenderWare:1 nearest,2 linear,3 nearest/mip-nearest,4 linear/mip-nearest,
 * 5 nearest/mip-linear,6 linear/mip-linear. 2D explicitly disables mip levels. */
/* Retain the existing PSP-style nearest transition between mip levels. */
typedef struct { int linear,mipmapped; } SaTextureFilter;
static inline SaTextureFilter sa_texture_filter(int mode,int allow_mips)
{
    SaTextureFilter p;
    p.linear=mode!=1&&mode!=3&&mode!=5;
    p.mipmapped=allow_mips&&mode>=3&&mode<=6;
    return p;
}
#endif
