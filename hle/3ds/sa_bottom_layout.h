/* SA lower-screen layout, matching the shipped GTA 3DS status rail.
 * Shared controller artwork is tinted at draw time, not destructively recolored. */
#ifndef SA_BOTTOM_LAYOUT_H
#define SA_BOTTOM_LAYOUT_H
#define SA_BOTTOM_WIDTH 320
#define SA_BOTTOM_HEIGHT 240
#define SA_STATUS_LEFT 240
#define SA_STATUS_WIDTH 80
#define SA_RULE_WIDTH 2
#define SA_THEME_R 0x3c
#define SA_THEME_G 0x4d
#define SA_THEME_B 0x30
#define SA_THEME_RGBA8 0xff304d3cu
/* RGBA8 uses R in the low byte, as elsewhere in the PICA backend. */
#define SA_TOUCH_L3_X 23
#define SA_TOUCH_L3_Y 26
#define SA_TOUCH_L3_W 125
#define SA_TOUCH_L3_H 79
#define SA_TOUCH_R3_X 173
#define SA_TOUCH_R3_Y 26
#define SA_TOUCH_R3_W 126
#define SA_TOUCH_R3_H 79
#define SA_TOUCH_CAMERA_X 28
#define SA_TOUCH_CAMERA_Y 119
#define SA_TOUCH_CAMERA_W 265
#define SA_TOUCH_CAMERA_H 103
#endif
