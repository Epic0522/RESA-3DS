#include "sa_touch.h"
#include "sa_bottom_layout.h"
enum { NONE, L3, R3, CAMERA };
static int visible, armed, was_held, zone, old_x, old_y;
static uint64_t last_activity;
static int inside(int x,int y,int bx,int by,int w,int h)
{ return x>=bx && x<bx+w && y>=by && y<by+h; }
static int hit(int x,int y)
{
    if(inside(x,y,SA_TOUCH_L3_X,SA_TOUCH_L3_Y,SA_TOUCH_L3_W,SA_TOUCH_L3_H)) return L3;
    if(inside(x,y,SA_TOUCH_R3_X,SA_TOUCH_R3_Y,SA_TOUCH_R3_W,SA_TOUCH_R3_H)) return R3;
    if(inside(x,y,SA_TOUCH_CAMERA_X,SA_TOUCH_CAMERA_Y,SA_TOUCH_CAMERA_W,SA_TOUCH_CAMERA_H)) return CAMERA;
    return NONE;
}
static uint8_t drag_axis(int delta)
{
    int v=128+delta*12;
    return v<0?0:v>255?255:(uint8_t)v;
}
uint16_t sa_touch_update(int held,int x,int y,uint64_t ms,uint8_t sticks[4])
{
    uint16_t buttons=0;
    if(held && !was_held) {
        old_x=x; old_y=y; last_activity=ms;
        if(!visible) { visible=1; armed=0; zone=NONE; }
        else if(armed) zone=hit(x,y);
    } else if(!held && was_held) {
        if(visible) armed=1;
        zone=NONE;
    } else if(held) {
        last_activity=ms;
        if(armed && zone==CAMERA) {
            sticks[0]=drag_axis(x-old_x); sticks[1]=drag_axis(y-old_y);
            old_x=x; old_y=y;
        }
    } else if(visible && ms-last_activity>=5000) {
        visible=armed=0; zone=NONE;
    }
    if(held && armed) {
        if(zone==L3) buttons|=1u<<1;
        if(zone==R3) buttons|=1u<<2;
    }
    was_held=held;
    return buttons;
}
int sa_touch_visible(void) { return visible; }
