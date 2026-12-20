#ifndef SA_LOWRIDER_H
#define SA_LOWRIDER_H
#include <stdint.h>
#include <strings.h>

/* Positional PS2 face bits are the physical Nintendo X/A/B/Y keys before
 * sa_pad_remap. LOWGAME reads the right stick, including both diagonal axes. */
static inline uint16_t sa_lowrider_pad(uint16_t pad, uint8_t sticks[4])
{
    if (pad & 0xf000u) {
        int x = !!(pad & (1u << 13)) - !!(pad & (1u << 15));
        int y = !!(pad & (1u << 14)) - !!(pad & (1u << 12));
        sticks[0] = x < 0 ? 0 : x > 0 ? 255 : 128;
        sticks[1] = y < 0 ? 0 : y > 0 ? 255 : 128;
    }
    return pad & 0x0fffu;
}

static inline unsigned sa_lowrider_direction(const char *name)
{
    static const char *names[] = {"up", "right", "down", "left", "upr", "downr", "downl", "upl"};
    for (unsigned i = 0; i < 8; ++i)
        if (!strcasecmp(name, names[i])) return i + 1;
    return 0;
}

int sa_lowrider_active(void);
const uint8_t *sa_lowrider_pixels(const char *name, uint32_t *key, int *w, int *h);
#endif
