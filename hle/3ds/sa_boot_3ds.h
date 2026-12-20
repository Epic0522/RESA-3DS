#ifndef SA_BOOT_3DS_H
#define SA_BOOT_3DS_H
#include <stdint.h>
int sa_loading_map_active(void);
void sa_boot_frame_presented(void);
void sa_boot_world_presented(void);
int sa_pause_bottom_hold(void);
const uint8_t *sa_loading_map_pixels(void);
void sa_boot_assets_close(void);
void sa_play_startup_movies(void);
void hle_gpu_movie_wait(void);
int sa_system_mainloop(void);
void sa_system_apt_finish(void);
void sa_system_apt_close(void);
#endif
