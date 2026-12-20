#ifndef SA_RADIO_CLOCK_H
#define SA_RADIO_CLOCK_H
/* The converted PAL radio uses two 18 kHz ADPCM rings, 384 blocks
 * each. The IOP schedules a refill eight blocks into each right half.
 * Track only an IRQ that was actually armed, never a wall-clock timer. */
typedef struct {
    uint32_t target, fills, irqs, previous;
} SaRadioClock;

static inline void sa_radio_clock_step(SaRadioClock *c, Spu2 *s, const SndDrv *a)
{
    const uint32_t addr = s->irqa & ~15u;
    if (a->state != SNDD_TRK_PLAYING || (addr != 0xac90 && addr != 0xb890) || s->irq_latched) {
        c->target = 0;
        return;
    }
    if (c->target != addr || c->fills != a->st.track_fills || c->irqs != a->st.track_irqs) {
        c->target = 0;
        if (!s->irq_enable) return;
        c->target = addr;
        c->fills = a->st.track_fills;
        c->irqs = a->st.track_irqs;
        c->previous = 0;
    }
    Spu2Voice *left = NULL, *right = NULL;
    unsigned parked = SPU2_VOICES;
    for (unsigned i = 0; i < SPU2_VOICES; ++i) {
        Spu2Voice *v = &s->v[i];
        if (v->pitch != 1536 || v->phase >= SPU2_ENV_RELEASE) continue;
        if (v->ssa == 0x9410 && v->blk >= 0x9410 && v->blk < 0xac10) left = v;
        if (v->ssa == 0xac10 && v->blk == 0x5000 && v->lsa == 0x5000) parked = i;
        if (v->ssa == 0xac10 && v->blk >= 0xac10 && v->blk < 0xc410) right = v;
    }
    /* If a still-keyed right voice landed on the silent park block,
     * restore its position as well. The driver reads NAX for track time.
     * Never key a voice on, or take a voice back from a different bank. */
    if (!right && left && parked < SPU2_VOICES) {
        right = &s->v[parked];
        right->lsa = right->ssa;
        spu2_set_position(s, parked, left->blk + 0x1800);
        right->idx = left->idx;
        right->counter = left->counter;
        if (s->irq_latched) { c->target = 0; return; }
    }
    /* At most 64 mixer ticks (24 source samples) per step. Require the
     * transition from the preceding block, not just a matching position.
     * A real IRQ always wins. Use the sibling only if the master is gone. */
    uint32_t block = right ? right->blk : left ? left->blk + 0x1800 : 0;
    if (block == addr && c->previous == addr - 16 && (!right || !s->irq_enable)) {
        s->irq_latched = 1;
        s->irq_enable = 0;
        c->target = 0;
    }
    c->previous = block;
}
#endif
