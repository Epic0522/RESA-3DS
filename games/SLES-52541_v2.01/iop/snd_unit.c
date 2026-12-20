/* snd_unit.c - the game's sound driver module, translated from the player's own disc (ps2rc.iop, generator snddrv:
 * snddrv_gen.c), on the generic IOP runtime (ps2rc/iop/rt) with its glue snd_glue.c; snd_driver.h is the interface.
 * One unit, so the IOP runtime gets this build's address-space size: PSP 1 MB (the driver's peak use is
 * 1,010,176 B; every address wraps inside it). */
/* This amalgamation includes libc headers through iop_rt.c before the host
 * coroutine implementation. On Darwin _XOPEN_SOURCE must be set first: it
 * includes the machine-state storage in ucontext_t. Defining it later leaves
 * a 56-byte object that getcontext/swapcontext overwrite. */
#if !defined(HLE_PSP) && !defined(HLE_3DS)
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#endif
#ifdef HLE_PSP
#define IOP_MEM_MASK 0xFFFFFu
#endif
#include "iop_rt.c"
#include "iop_rt_libs.c"
#if !defined(HLE_PSP) && !defined(HLE_3DS)
#include "iop_rt_ucontext.c"
#endif
#include "snddrv_gen.c"
#include "snd_glue.c"
