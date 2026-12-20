#ifndef SA_TOUCH_H
#define SA_TOUCH_H
#include <stdint.h>
uint16_t sa_touch_update(int held, int x, int y, uint64_t ms, uint8_t sticks[4]);
int sa_touch_visible(void);
#endif
