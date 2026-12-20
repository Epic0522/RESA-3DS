#ifndef HLE_AUDIO_IO_3DS_H
#define HLE_AUDIO_IO_3DS_H
#include "snd_driver.h"
int hle_3ds_audio_io_wrap(SnddIo *io);
int hle_3ds_audio_stream_pending(void);
void hle_3ds_audio_io_suspend(int);
void hle_3ds_audio_io_shutdown(void);
#endif
