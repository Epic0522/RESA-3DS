/* audio_hostio.h - host implementation of the sound driver's data interface (SnddIo) over an extracted disc folder
 * (tests, tools and the host boot harness). Resolves the IOP's "AUDIO\\SFX\\GENRL01.PAK" style paths case-
 * insensitively against the folder (the v2.01 extraction mixes "audio/CONFIG/BankLkup.dat" and "GENRL01.pak"), keeps
 * a few files open, and can simulate asynchronous completion (every distinct request first answers PENDING) so tests
 * exercise the driver's retry paths. Host-only: stdio + POSIX dirent; the PSP platform provides its own SnddIo. */
#ifndef AUDIO_HOSTIO_H
#define AUDIO_HOSTIO_H

#include <stdint.h>
#include <stdio.h>
#include "snd_driver.h"
#include "audio_radio_map.h"

#ifdef HLE_3DS
#define AUDIO_HOSTIO_FILES 8
#else
#define AUDIO_HOSTIO_FILES 24
#endif
#define AUDIO_HOSTIO_PENDING_SLOTS 64

typedef struct AudioHostIo {
    char root[1024];
    struct { char key[64]; FILE *f; uint32_t size, cursor; uint64_t age; AudioRadioMap radio; } files[AUDIO_HOSTIO_FILES];
    int nfiles;
    uint64_t clock;
    int simulate_pending;               /* 1: each new (path, offset, size, dst) answers PENDING once */
    struct { uint32_t hash; uint8_t used; } pend[AUDIO_HOSTIO_PENDING_SLOTS];
#ifdef HLE_3DS
    /* PSP-sized stream cache; identity is a path, never an evictable fd slot. */
    struct { char path[64]; uint32_t block, length; uint64_t age;
             uint8_t data[16384]; } cache[16];
    uint64_t cache_clock;
    uint32_t cache_hits, cache_misses;
#endif
    uint64_t bytes_read;
    uint32_t reads, pendings, errors;
} AudioHostIo;

int audio_hostio_init(AudioHostIo *h, const char *disc_root);    /* 0 ok */
void audio_hostio_bind(AudioHostIo *h, SnddIo *io);
void audio_hostio_close(AudioHostIo *h);
/* resolve an IOP path to a host path (case-insensitive); 0 ok */
int audio_hostio_resolve(const AudioHostIo *h, const char *iop_path, char *out, size_t cap);

#endif
