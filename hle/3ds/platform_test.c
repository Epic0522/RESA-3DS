/* Standalone platform diagnostic. No game data or generated game code. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hle_plat.h"

static hle_hostctx caller, workers[2];
static unsigned counts[2], failures;
static uint32_t initial_fpscr;
static uint32_t fpscr(void) { uint32_t x; __asm__ volatile("vmrs %0, fpscr" : "=r"(x)); return x; }
static void set_fpscr(uint32_t x) { __asm__ volatile("vmsr fpscr, %0" :: "r"(x)); }
static void worker(unsigned id)
{
    volatile uint32_t local[4] = {0x12345678, id, 0x87654321, 0xcafe1234};
    uint32_t mode = (initial_fpscr & ~(3u << 22)) | ((id + 1) << 22);
    set_fpscr(mode);
    for (;;) {
        uint32_t lo = 0x12340000u + id, hi = 0x56780000u + id, a, b;
        __asm__ volatile("vmov d8, %0, %1" :: "r"(lo), "r"(hi) : "d8");
        ++counts[id];
        hle_plat_ctx_swap(&workers[id], &caller);
        __asm__ volatile("vmov %0, %1, d8" : "=r"(a), "=r"(b));
        if (a != lo || b != hi || (fpscr() & (3u << 22)) != (mode & (3u << 22))
            || local[0] != 0x12345678 || local[1] != id || local[2] != 0x87654321
            || local[3] != 0xcafe1234) ++failures;
    }
}
static void worker0(void) { worker(0); }
static void worker1(void) { worker(1); }

int main(void)
{
    gfxInitDefault();
    consoleInit(GFX_TOP, NULL);
    printf("PS2RC / REGTA platform diagnostic\nNot San Andreas\n\n");
    initial_fpscr = fpscr();
    const size_t bytes = 32768;
    void *stacks[2] = {hle_plat_stack_alloc(bytes), hle_plat_stack_alloc(bytes)};
    hle_plat_ctx_make(&workers[0], stacks[0], bytes, worker0);
    hle_plat_ctx_make(&workers[1], stacks[1], bytes, worker1);
    double before = hle_host_seconds();
    for (unsigned i = 0; i < 10000; ++i) {
        hle_plat_ctx_swap(&caller, &workers[i & 1]);
        if ((fpscr() & (3u << 22)) != (initial_fpscr & (3u << 22))) ++failures;
    }
    double elapsed = hle_host_seconds() - before;
    size_t used[2];
    for (unsigned i = 0; i < 2; ++i) {
        used[i] = hle_plat_stack_used(stacks[i], bytes);
        if (*(uint32_t *)stacks[i] != 0xa5a5a5a5 || used[i] >= bytes) ++failures;
    }
    if (counts[0] != 5000 || counts[1] != 5000 || elapsed < 0) ++failures;
    char report[512];
    snprintf(report, sizeof report,
        "PS2RC_PLATFORM_TEST %s\nresumes=%u,%u failures=%u\nstack=%u,%u / %u bytes\nelapsed=%.6f s\n",
        failures ? "FAIL" : "PASS", counts[0], counts[1], failures,
        (unsigned)used[0], (unsigned)used[1], (unsigned)bytes, elapsed);
    printf("%s\nSTART: exit\n", report);
    svcOutputDebugString(report, strlen(report));
    free(stacks[0]); free(stacks[1]);
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gfxFlushBuffers(); gfxSwapBuffers(); gspWaitForVBlank();
    }
    gfxExit();
    return failures ? 1 : 0;
}
