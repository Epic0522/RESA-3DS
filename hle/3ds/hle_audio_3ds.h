#ifndef HLE_AUDIO_3DS_H
#define HLE_AUDIO_3DS_H
#include <stdint.h>
int hle_3ds_audio_init(void);
void hle_3ds_audio_sink(void *unused, const int16_t *stereo, uint32_t frames);
uint32_t hle_3ds_audio_buffered_frames(void);
void hle_3ds_audio_shutdown(void);
#endif
