#include "hle.h"
#include "sa_control_text.h"
extern int sa_pad_menu_active(void);
static void text_call(R5900Ctx*c,unsigned argument,void(*guest)(R5900Ctx*))
{
    uint32_t text=c->r[argument].w[0],sp=c->r[29].w[0];
    if(!text||text>=hle_ram_end){guest(c);return;}
    size_t limit=hle_ram_end-text;if(limit>4096)limit=4096;
    const char*source=gptr(text,limit);size_t n=strnlen(source,limit);
    if(n==limit){guest(c);return;}
    if(!sa_pad_menu_active()&&!memchr(source,'~',n)&&!strstr(source,"analog")&&!strstr(source,"Analog")&&!strstr(source,"ANALOG")&&!strstr(source,"card")&&!strstr(source,"Card")&&!strstr(source,"CARD")&&!strstr(source,"PlayStation")&&!strstr(source,"PS2")){guest(c);return;}
    char converted[4096];
    if(!sa_control_text(converted,sizeof converted,source,n,sa_pad_menu_active())){guest(c);return;}
    unsigned size=((unsigned)strlen(converted)+1+15)&~15u;
    if(sp<size+0x100000u||sp>=hle_ram_end){guest(c);return;}
    uint64_t old_sp=c->r[29].d[0],old_arg=c->r[argument].d[0];
    /* Native font processing copies characters into its own render buffer.
     * This scoped guest-stack string survives all nested width/layout calls. */
    uint32_t buffer=sp-size;memcpy(gptr(buffer,size),converted,strlen(converted)+1);
    c->r[29].d[0]=buffer;c->r[argument].d[0]=buffer;
    guest(c);
    c->r[29].d[0]=old_sp;c->r[argument].d[0]=old_arg;
}
extern void fn_002a71f0__guest(R5900Ctx*);
extern void fn_002a7aa0__guest(R5900Ctx*);

/* PAL PRINT_BIG subtracts one from the SCM style at 001fdfe8.
 * The HUD copies each entry to a 128-byte slot at 002a9860. Style 1
 * (results) stays untouched. Style 2 goes to the bottom-right title
 * via 002b017c, where both CountLines and PrintString see the slot. */
enum { MISSION_TITLE_BUFFER = 0x7c3520u + (2u - 1u) * 128u };

/* Match the vehicle label's FONT_MENU at 002ada58, then restore CFont. */
static void mission_title(R5900Ctx *c)
{
    uint8_t *font=gptr(0x7c0000+12244,2);
    uint8_t saved[2]={font[0],font[1]};
    float *scale=gptr(0x7c0000+12196,8);
    float original[2]={scale[0],scale[1]};
    font[0]=0;
    font[1]=2;
    /* The native right edge is x=620. Leave 40 units for the left margin
     * and the outline when a translated title is particularly long. */
    R5900Ctx measure=*c;
    measure.r[4].d[0]=c->r[5].w[0];
    measure.r[5].d[0]=1;
    measure.r[6].d[0]=0;
    fn_002a7aa0__guest(&measure);
    float width=measure.fpr[0].f;
    if(width>580.0f){
        /* Keep the vehicle glyphs proportional on long names. */
        float fit=580.0f/width;
        scale[0]*=fit;
        scale[1]*=fit;
    }
    fn_002a71f0__guest(c);
    memcpy(scale,original,sizeof original);
    font[0]=saved[0];
    font[1]=saved[1];
}
HLE(002a71f0)
{
    if(c->r[5].w[0]==MISSION_TITLE_BUFFER)mission_title(c);
    else text_call(c,5,fn_002a71f0__guest);
}
HLE(002a7aa0){text_call(c,4,fn_002a7aa0__guest);}
