#include "sa_boot_3ds.h"
/* Platform foundation only: caller owns libctru service initialization.
 * No game bootstrap, renderer or audio device is wired yet. */
#include <3ds.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "hle_plat.h"
#include "hle_hitch.h"
#include "sa_touch.h"
#include "sa_pad_mapping.h"
extern int sa_pad_menu_active(void);

_Static_assert(offsetof(hle_hostctx, d) == 40, "context VFP offset");
_Static_assert(offsetof(hle_hostctx, fpscr) == 104, "context FPSCR offset");
static uint64_t start_ticks;
static int clock_started;
static int64_t pace_shift;

void *hle_plat_stack_alloc(size_t size)
{
    void *p = memalign(16, size);
    if (!p) hle_plat_exit(ENOMEM);
    memset(p, 0xa5, size);
    return p;
}
__attribute__((used, noreturn)) static void context_entry(void (*fn)(void))
{
    fn();
    /* Guest thread exit must go through the scheduler, never return into a stale LR. */
    hle_plat_exit(EINVAL);
}
/* r4 holds the entry function across the initial context restore. */
__asm__(".arm\n.type hle_3ds_context_entry,%function\n"
        "hle_3ds_context_entry:\nmov r0,r4\nb context_entry\n");
extern void hle_3ds_context_entry(void);
void hle_plat_ctx_make(hle_hostctx *ctx, void *stack, size_t size, void (*fn)(void))
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->r[0] = (uintptr_t)fn;
    ctx->r[8] = ((uintptr_t)stack + size) & ~(uintptr_t)7;
    ctx->r[9] = (uintptr_t)hle_3ds_context_entry;
    /* Preserve the caller's FP environment. EE rounding is a separate boot policy. */
    __asm__ volatile("vmrs %0, fpscr" : "=r"(ctx->fpscr));
}
size_t hle_plat_stack_used(void *stack, size_t size)
{
    const unsigned char *p = stack;
    size_t n = 0;
    while (n < size && p[n] == 0xa5) ++n;
    return size - n;
}
void *hle_plat_big_alloc(size_t size)
{
    void *p = memalign(16, size);
    if (!p) hle_plat_exit(ENOMEM);
    memset(p, 0, size);
    return p;
}
double hle_host_seconds(void)
{
    uint64_t now = svcGetSystemTick();
    if (!clock_started) { start_ticks = now; clock_started = 1; }
    return (double)(now - start_ticks) / SYSCLOCK_ARM11;
}
uint64_t hle_plat_pace_now_us(void)
{
    int64_t us = (int64_t)(hle_host_seconds() * 1000000.0) - pace_shift;
    return us > 0 ? (uint64_t)us : 0;
}
void hle_plat_pace_adjust(int64_t us) { pace_shift += us; }
void hle_plat_pace(uint64_t vtime)
{
    uint64_t due = vtime / 294912000u * 1000000u
                 + vtime % 294912000u * 1000000u / 294912000u;
    uint64_t now = hle_plat_pace_now_us();
    if(due<=now)return;
    uint64_t began=hle_hitch_now_us();
    while (due > now) {
        uint64_t delay = due - now;
        /* Keep the system responsive during a distant event. */
        if (delay > 20000) delay = 20000;
        svcSleepThread((int64_t)delay * 1000);
        if (!sa_system_mainloop()) hle_plat_exit(0);
        now = hle_plat_pace_now_us();
    }
    hle_hitch_us[HITCH_PACE]+=hle_hitch_now_us()-began;
}
extern void sa_log_write(const char*,size_t);
void hle_plat_log_write(const char *s, size_t n) { sa_log_write(s,n); }
void hle_plat_log_flush(void) { fflush(stderr); }
void hle_plat_milestone(const char *s) { fprintf(stderr, "%s\n", s); }
void hle_plat_result_line(const char *s) { hle_plat_milestone(s); }
int hle_plat_shot(const char *tag, char *why, unsigned n)
{
    (void)tag;
    if (n) snprintf(why, n, "3DS screenshot backend not implemented");
    return -1;
}
int hle_plat_open(const char *path)
{
    int h=open(path,O_RDONLY);
    if(h<0) { int e=errno; fprintf(stderr,"3DS open failed errno=%d: %s\n",e,path); errno=e; }
    return h;
}
int64_t hle_plat_pread(int h, uint64_t off, void *dst, uint32_t n)
{
    /* libctru/newlib off_t is signed 32-bit. Never wrap a disc offset. */
    if (off > INT32_MAX || n > INT32_MAX - off) { errno = EOVERFLOW; return -1; }
    if (lseek(h, (off_t)off, SEEK_SET) < 0) return -1;
    return read(h, dst, n); /* all guest coroutines run on one OS thread */
}
int64_t hle_plat_size(int h) { struct stat st; return fstat(h, &st) ? -1 : st.st_size; }
const char *hle_plat_disc_root(void) { return "sdmc:/3ds/resa/disc"; }
#include "sa_pad_axes.h"
#include "sa_lowrider.h"
static uint8_t axis(float value) { int v=128+(int)(value*128);return v<0?0:v>255?255:v; }
uint16_t hle_plat_pad_read(uint8_t sticks[4])
{
    extern void sa_bgm_pause(int);
    sa_bgm_pause(sa_pad_menu_active());
    hidScanInput();
    u32 k = hidKeysHeld();
    static int cheat_chord;
    int chord=(k&(KEY_L|KEY_R|KEY_ZL|KEY_ZR))==(KEY_L|KEY_R|KEY_ZL|KEY_ZR);
    if(chord&&!cheat_chord){extern void sa_cheats_request(void);sa_cheats_request();}
    cheat_chord=chord;
    if(chord){memset(sticks,128,4);return 0;}
    circlePosition l, r;
    hidCircleRead(&l);
    hidCstickRead(&r);
    float lx,ly,rx,ry;
    sa_pad_stick(l.dx,l.dy,0,&lx,&ly);sa_pad_stick(r.dx,r.dy,1,&rx,&ry);
    sticks[0]=axis(rx);sticks[1]=axis(-ry);
    sticks[2]=axis(lx);sticks[3]=axis(-ly);
    const u32 keys[16] = {KEY_SELECT, 0, 0, KEY_START, KEY_DUP, KEY_DRIGHT,
        KEY_DDOWN, KEY_DLEFT, KEY_ZL, KEY_ZR, KEY_L, KEY_R, KEY_X, KEY_A, KEY_B, KEY_Y};
    uint16_t pad = 0;
    for (unsigned i = 0; i < 16; ++i) if (k & keys[i]) pad |= 1u << i;
    int lowrider = sa_lowrider_active();
    if (lowrider) pad = sa_lowrider_pad(pad, sticks);
    static SaPadMode pad_mode;
    pad=sa_pad_update(&pad_mode,pad,sa_pad_menu_active());
    touchPosition touch={0};
    if(k & KEY_TOUCH) hidTouchRead(&touch);
    uint8_t touch_sticks[4];
    memcpy(touch_sticks, sticks, sizeof touch_sticks);
    uint16_t touch_pad = sa_touch_update((k & KEY_TOUCH)!=0,touch.px,touch.py,osGetTime(),touch_sticks);
    if (lowrider) pad |= touch_pad & 0x0fffu;
    else {
        pad |= touch_pad;
        memcpy(sticks, touch_sticks, sizeof touch_sticks);
    }
#ifdef SA_MISSION_QA
    extern void sa_qa_pad(uint8_t *,uint32_t);
    sa_qa_pad(sticks,k);
#endif
    return pad;
}
void hle_plat_backtrace(void) {}
void hle_plat_note_mmio(void *ra, uint32_t addr) { (void)ra; (void)addr; }
void hle_3ds_cleanup(void);
/* Keep release logging disabled. Persist the reason once, at controlled exit,
 * before app/audio/GPU teardown can hide the original failure. */
void sa_3ds_exit_probe_write(int code)
{
    static int written;
    if(written)return;
    written=1;
    extern const char *hle_exit_reason(void);
    extern uint64_t hle_frame,hle_mainloop_iters;
    extern void sa_finale_exit_dump(FILE *);
    FILE *f=fopen("sdmc:/3ds/resa/last_exit.txt.tmp","w");
    if(!f)return;
    fprintf(f,"SA exit diagnostic 20261102-opt17\nexit_code=%d reason=%s\n",code,hle_exit_reason());
    fprintf(f,"host_seconds=%.3f frame=%llu mainloop=%llu\n",hle_host_seconds(),
        (unsigned long long)hle_frame,(unsigned long long)hle_mainloop_iters);
    sa_finale_exit_dump(f);
    int ok=!ferror(f);
    ok=fclose(f)==0&&ok;
    if(ok)rename("sdmc:/3ds/resa/last_exit.txt.tmp","sdmc:/3ds/resa/last_exit.txt");
}
void hle_plat_exit(int code)
{
    sa_3ds_exit_probe_write(code);
    hle_3ds_cleanup();
    hle_plat_log_flush();
    exit(code);
}
const char *hle_plat_fn_name(void *pc) { (void)pc; return NULL; }
int hle_plat_hw_totals(uint64_t tot[20], uint64_t *us) { (void)tot; (void)us; return 0; }
int hle_plat_hw_door(uint32_t raw[20]) { (void)raw; return 0; }
void *hle_plat_prof_alloc(size_t n) { return calloc(1, n); }
int hle_plat_write_file(const char *name, const void *data, size_t n)
{
    FILE *f = fopen(name, "wb");
    if (!f) return -1;
    int ok = fwrite(data, 1, n, f) == n;
    if (fclose(f)) ok = 0;
    return ok ? 0 : -1;
}
