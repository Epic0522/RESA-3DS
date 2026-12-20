#ifndef HLE_GPU_H
#define HLE_GPU_H
#include "hle_render.h"
int hle_gpu_init(void);
void hle_gpu_memory_report(void);
int hle_gpu_cash_text(const uint8_t *text,const uint8_t colour[4]);
void hle_gpu_pixel_font(int enabled);
void hle_gpu_radar_opacity(float opacity);
void hle_gpu_bottom_rect(float x0,float y0,float x1,float y1,int r,int g,int b,int a);
void hle_gpu_bottom_view(int enabled, float sx, float sy, float tx, float ty);
void hle_gpu_skin3(const RndSkinVtx *, unsigned, const Rnd3State *, const float *, const float *, int,
                   const uint8_t *, int, int, const uint16_t *, unsigned, const float (*)[12], unsigned, const RndSkinLight *, int);
void hle_gpu_mesh3(const RndGpuVtx *, int, int, const Rnd3State *, const float *, const float *, int, const uint8_t *, int, int, const uint16_t *, unsigned, int);
void hle_gpu_draw2(const RndVtx *, int, const RndState *, const uint8_t *, int, int, int, int, int);
void hle_gpu_draw3(const Rnd3Vtx *, int, const Rnd3State *, const uint8_t *, int, int);
void hle_gpu_clear(const uint8_t *, int);
void hle_gpu_forget(uint32_t);
int hle_gpu_texture_resident(uint32_t raster,int mipmapped);
int hle_gpu_postfx_mul(const float k[3]);
void hle_gpu_flip(void);
void hle_gpu_kick(void);
void hle_gpu_close(void);
/* Finish all reads before retained geometry is rewritten or freed. */
uint64_t hle_gpu_geometry_epoch(void);
void hle_gpu_geometry_wait(uint64_t last_used);
#endif
