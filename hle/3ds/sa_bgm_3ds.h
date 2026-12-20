#ifndef SA_BGM_3DS_H
#define SA_BGM_3DS_H
#include "hle.h"
void sa_bgm_command(R5900Ctx*,uint32_t);
int sa_bgm_locked(void);
void sa_bgm_draw(R5900Ctx*);
void sa_bgm_gain(float);
void sa_bgm_pause(int);
void sa_bgm_suspend(int);
void sa_bgm_shutdown(void);
void sa_bgm_init(void);
void sa_bgm_reset(void);
void sa_bgm_menu_init(void);
int sa_bgm_enabled(void);
#endif
