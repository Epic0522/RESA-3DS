/* Bounded PCM transport. Only the mixer thread produces/queues buffers; NDSP
 * owns each queued buffer until DONE. Never wait on DSP from a game RPC. */
#include <3ds.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include "hle_audio_3ds.h"
#include "sa_bgm_3ds.h"
#define AUDIO_BUFFERS 6
#define AUDIO_FRAMES 1024
static ndspWaveBuf waves[AUDIO_BUFFERS];
static int16_t *pcm;
static unsigned next_buffer, filled;
static int ready;
static uint64_t dropped_frames, submitted_frames, underruns;
static int was_empty;
static atomic_uint probe_dropped,probe_submitted,probe_underruns;
void hle_3ds_audio_transport_read(uint32_t*d,uint32_t*s,uint32_t*u){
 *d=atomic_load(&probe_dropped);*s=atomic_load(&probe_submitted);*u=atomic_load(&probe_underruns);
}
void hle_3ds_audio_transport_dump(FILE*f){
 uint32_t d,s,u;hle_3ds_audio_transport_read(&d,&s,&u);
 fprintf(f,"ndsp_transport counters_mod32=1 dropped_frames=%u submitted_frames=%u underruns=%u\n",(unsigned)d,(unsigned)s,(unsigned)u);
}

int hle_3ds_audio_init(void)
{
    if (ready) return 1;
    Result rc = ndspInit();
    if (R_FAILED(rc)) {
        fprintf(stderr, "NDSP init failed: %08lx (DSP firmware required)\n", (unsigned long)rc);
        return 0;
    }
    pcm = linearAlloc(AUDIO_BUFFERS * AUDIO_FRAMES * 4);
    if (!pcm) { ndspExit(); return 0; }
    memset(waves, 0, sizeof waves);
    for (unsigned i = 0; i < AUDIO_BUFFERS; ++i) {
        waves[i].data_vaddr = pcm + i * AUDIO_FRAMES * 2;
        waves[i].nsamples = AUDIO_FRAMES;
    }
    next_buffer = filled = 0;
    dropped_frames = submitted_frames = underruns = 0;
    was_empty = 1;
    atomic_store(&probe_dropped,0);atomic_store(&probe_submitted,0);atomic_store(&probe_underruns,0);
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetRate(0, 48000.0f);
    /* SPU2 mixes at48kHz; NDSP runs at~32.73kHz. Let DSP apply its
     * rate-dependent polyphase filter instead of nearest sample dropping. */
    ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
    float mix[12] = {1.0f, 1.0f};
    ndspChnSetMix(0, mix);
    ready = 1;
    sa_bgm_init();
    fprintf(stderr, "NDSP: stereo 48000 Hz, six 1024-frame buffers\n");
    return 1;
}

/* Called only by the producer. Counting the playing block in full is
 * conservative by at most 1024 frames and avoids racing a sample-position read. */
uint32_t hle_3ds_audio_buffered_frames(void)
{
    uint32_t queued_frames=0;
    if(!ready)return 0;
    for(unsigned i=0;i<AUDIO_BUFFERS;++i) {
        int status=waves[i].status;
        if(status==NDSP_WBUF_QUEUED || status==NDSP_WBUF_PLAYING)
            queued_frames+=AUDIO_FRAMES;
    }
    int empty=queued_frames==0;
    if(empty && !was_empty && submitted_frames){++underruns;atomic_store(&probe_underruns,(unsigned)underruns);}
    was_empty=empty;
    return queued_frames+filled;
}

void hle_3ds_audio_sink(void *unused, const int16_t *stereo, uint32_t frames)
{
    (void)unused;
    if (!ready) return;
    while (frames) {
        ndspWaveBuf *w = &waves[next_buffer];
        if (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING) {
            dropped_frames += frames;atomic_store(&probe_dropped,(unsigned)dropped_frames);
            return;
        }
        unsigned n = AUDIO_FRAMES - filled;
        if (n > frames) n = frames;
        memcpy(pcm + (next_buffer * AUDIO_FRAMES + filled) * 2, stereo, n * 4);
        filled += n;
        frames -= n;
        stereo += n * 2;
        if (filled == AUDIO_FRAMES) {
            DSP_FlushDataCache(w->data_vaddr, AUDIO_FRAMES * 4);
            ndspChnWaveBufAdd(0, w);
            submitted_frames += AUDIO_FRAMES;atomic_store(&probe_submitted,(unsigned)submitted_frames);
            next_buffer = (next_buffer + 1) % AUDIO_BUFFERS;
            filled = 0;
        }
    }
}

void hle_3ds_audio_shutdown(void)
{
    if (!ready) return;
    sa_bgm_shutdown();
    ready = 0;
    ndspChnWaveBufClear(0);
    ndspChnReset(0);
    ndspExit();
    linearFree(pcm);
    pcm = NULL;
    fprintf(stderr, "NDSP stopped: submitted=%llu dropped=%llu frames underruns=%llu\n",
            (unsigned long long)submitted_frames, (unsigned long long)dropped_frames, (unsigned long long)underruns);
}
