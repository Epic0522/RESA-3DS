/* audio_host.c - see audio_host.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_host.h"
#include "audio_hostio.h"
#include "spu2_lite.h"
#ifdef HLE_3DS
#include <3ds.h>
#include "hle_audio_3ds.h"
#include "hle_audio_io_3ds.h"
#include "sa_worker_core.h"
#include "sa_radio_clock.h"
#endif

struct AudioHost {
    SndDrv a;
    Spu2 e;
    AudioHostIo io;
    uint8_t *ram;
    uint64_t last_us;                  /* clock of the previous fno 1 (minus the carried remainder) */
    int started;
    FILE *wav;
    uint32_t wav_frames;
#ifdef HLE_3DS
    Thread worker;
    SaRadioClock radio;
    /* Only the mixer may touch these while pending. A delayed RPC must
     * never retain a pointer into a game packet after the caller returns. */
    uint8_t request[SNDD_PACKET_SIZE], response[SNDD_PACKET_SIZE];
    LightLock lock;
    LightEvent reply, wake, parked;
    int suspended,control_batch;
    int32_t probe_state,probe_reply[24];unsigned probe_count;
    struct {
        uint64_t clock, ms; int pending, hold;
        uint32_t buffered,dropped,submitted,underruns,retired,irqa,irqs;
        int32_t command, track;
        struct { int32_t rate; int16_t slot,sound,start,left,right;
            uint16_t pitch,env,phase;uint32_t nax,ssa,lsa; } voice[48];
    } probe[24];
    uint64_t rpc_calls,rpc_ms,rpc_max;unsigned retired_stream_voices;
    int stopping, pending, result;
    uint32_t fno, ssize, rsize;
    const void *send;
    void *recv;
#endif
    FILE *rec;                         /* HLE_AUDIO_REC=<file> records every RPC (audio bench input) */
};

#ifdef HLE_3DS
#include "sa_stream_retire.h"
static AudioHost *live_audio;
extern void hle_3ds_audio_transport_read(uint32_t*,uint32_t*,uint32_t*) __attribute__((weak));
void audio_host_3ds_probe_reset(void){AudioHost*h=live_audio;if(!h)return;LightLock_Lock(&h->lock);h->probe_count=0;LightLock_Unlock(&h->lock);}
void audio_host_3ds_probe_dump(FILE*f){
 AudioHost*h=live_audio;if(!h){fprintf(f,"native_audio=unavailable\n");return;}
 LightLock_Lock(&h->lock);
 fprintf(f,"native_audio worker=%d hold=%d suspended=%d rpc=%llu driver=%d\n",h->worker!=NULL,h->control_batch,h->suspended,(unsigned long long)h->rpc_calls,(int)h->probe_state);
 for(unsigned i=0;i<h->probe_count;i++){
  fprintf(f,"native_reply[%u]=%d clock=%llu ms=%llu io_pending=%d hold=%d command=%d track=%d\n",i,(int)h->probe_reply[i],(unsigned long long)h->probe[i].clock,(unsigned long long)h->probe[i].ms,h->probe[i].pending,h->probe[i].hold,(int)h->probe[i].command,(int)h->probe[i].track);
  fprintf(f," native_transport[%u] buffered=%u dropped=%u submitted=%u underruns=%u\n",i,(unsigned)h->probe[i].buffered,(unsigned)h->probe[i].dropped,(unsigned)h->probe[i].submitted,(unsigned)h->probe[i].underruns);
  fprintf(f," native_irq[%u] delivered=%u address=%x retired_slot0=%u\n",i,(unsigned)h->probe[i].irqs,(unsigned)h->probe[i].irqa,(unsigned)h->probe[i].retired);
  for(unsigned v=0;v<48;v++){
   if(h->probe[i].voice[v].phase==SPU2_ENV_STOPPED&&h->probe[i].voice[v].rate==-1&&h->probe[i].voice[v].slot==-1)continue;
   fprintf(f," logical_request_and_physical_spu_index=%u request_rate=%d slot=%d sound=%d start=%d vol=%d,%d spu_pitch=%u env=%u phase=%u nax=%x ssa=%x lsa=%x\n",v,(int)h->probe[i].voice[v].rate,h->probe[i].voice[v].slot,h->probe[i].voice[v].sound,h->probe[i].voice[v].start,h->probe[i].voice[v].left,h->probe[i].voice[v].right,h->probe[i].voice[v].pitch,h->probe[i].voice[v].env,h->probe[i].voice[v].phase,(unsigned)h->probe[i].voice[v].nax,(unsigned)h->probe[i].voice[v].ssa,(unsigned)h->probe[i].voice[v].lsa);
  }
 }
 LightLock_Unlock(&h->lock);
}
extern void sa_log_write(const char *,size_t) __attribute__((weak));
void audio_host_wait_observed(uint64_t us) __attribute__((weak));
void audio_host_wait_observed(uint64_t us){(void)us;}
/* One OS thread owns both driver coroutines and mixing. Game RPC callers wait
 * for their reply, but a stalled game no longer stops the 48kHz sound clock. */
static void audio_worker(void *arg)
{
    AudioHost *h=arg;
    uint64_t report_at=osGetTime(),mix_ticks=0,rpc_ticks=0;
    uint32_t mixed=0,calls=0;
    for (;;) {
        LightLock_Lock(&h->lock);
        int stop=h->stopping, pending=h->pending, suspended=h->suspended, control_batch=h->control_batch;
        if(suspended){LightEvent_Clear(&h->wake);LightEvent_Signal(&h->parked);}
        LightLock_Unlock(&h->lock);
        if(stop) break;
        if(suspended){LightEvent_Wait(&h->wake);continue;}
        if(pending) {
            uint64_t began=svcGetSystemTick();
            int r=sndd_rpc(&h->a,h->fno,h->send,h->ssize,h->recv,h->rsize,0);
            h->retired_stream_voices+=sa_stream_retire_ready(&h->e,h->a.state);
            rpc_ticks+=svcGetSystemTick()-began;++calls;
            LightLock_Lock(&h->lock);
            h->result=r;h->pending=0;h->probe_state=h->a.state;
            if(h->fno==1&&h->ssize>=SNDD_PACKET_SIZE&&h->rsize>=0xac0&&h->probe_count<24&&h->a.state==-3){
                unsigned i=h->probe_count++;const uint8_t*p=h->send;
                memcpy(&h->probe_reply[i],(const uint8_t*)h->recv+0xabc,4);
                h->probe[i].clock=h->e.clock;h->probe[i].ms=osGetTime();
                h->probe[i].buffered=hle_3ds_audio_buffered_frames();
                h->probe[i].retired=h->retired_stream_voices;h->probe[i].irqa=h->e.irqa;h->probe[i].irqs=(uint32_t)h->a.st.track_irqs;
                if(hle_3ds_audio_transport_read)hle_3ds_audio_transport_read(&h->probe[i].dropped,&h->probe[i].submitted,&h->probe[i].underruns);
                h->probe[i].pending=sndd_stream_io_pending(&h->a);h->probe[i].hold=h->control_batch;
                memcpy(&h->probe[i].command,p+0xabc,4);memcpy(&h->probe[i].track,p+0xab0,4);
                for(unsigned v=0;v<48;v++){
                    memcpy(&h->probe[i].voice[v].rate,p+0x414+v*4,4);
                    memcpy(&h->probe[i].voice[v].slot,p+0x5f4+v*2,2);
                    memcpy(&h->probe[i].voice[v].sound,p+0x654+v*2,2);
                    memcpy(&h->probe[i].voice[v].start,p+0x594+v*2,2);
                    memcpy(&h->probe[i].voice[v].left,p+0x4d4+v*4,2);
                    memcpy(&h->probe[i].voice[v].right,p+0x4d6+v*4,2);
                    h->probe[i].voice[v].pitch=h->e.v[v].pitch;
                    h->probe[i].voice[v].env=h->e.v[v].env;
                    h->probe[i].voice[v].phase=h->e.v[v].phase;
                    h->probe[i].voice[v].nax=spu2_get_nax(&h->e,v);
                    h->probe[i].voice[v].ssa=h->e.v[v].ssa;h->probe[i].voice[v].lsa=h->e.v[v].lsa;
                }
            }
            LightEvent_Signal(&h->reply);
            LightLock_Unlock(&h->lock);
        }
        /* A startup hold may be published while a packet RPC was pending.
         * Re-read after the reply before consuming any new sound samples. */
        LightLock_Lock(&h->lock);control_batch=h->control_batch;LightLock_Unlock(&h->lock);
        if(h->a.initialised && !control_batch) {
            /* DSP consumption is the clock. A second wall clock drifts and
             * eventually fills the ring, dropping audible chunks. Keep three
             * blocks queued (43-64 ms), including the partial producer block. */
            uint32_t buffered=hle_3ds_audio_buffered_frames();
            uint32_t todo=buffered<3072?3072-buffered:0;
            if(todo>512)todo=512;
            uint64_t began=svcGetSystemTick();
            mixed+=todo;
            while(todo) {
                h->retired_stream_voices+=sa_stream_retire_ready(&h->e,h->a.state);
                sndd_service(&h->a);
                /* A completed OS read still needs its IOP poll and SPU DMA.
                 * Keep the sound clock held through that ownership transfer. */
                if(sndd_stream_io_pending(&h->a))break;
                uint32_t n=todo>64?64:todo;
                spu2_advance(&h->e,n);
                sa_radio_clock_step(&h->radio,&h->e,&h->a);
                sndd_service(&h->a);
                todo-=n;
            }
            mix_ticks+=svcGetSystemTick()-began;
        }
        uint64_t now=osGetTime();
        if(now-report_at>=10000){
            char line[256];
            int n=snprintf(line,sizeof line,"Audio worker interval: %llu ms, %u frames, %u RPC, mix %llu us, driver %llu us (wall active, includes preemption)\n",
                (unsigned long long)(now-report_at),(unsigned)mixed,(unsigned)calls,
                (unsigned long long)(mix_ticks*1000000u/SYSCLOCK_ARM11),
                (unsigned long long)(rpc_ticks*1000000u/SYSCLOCK_ARM11));
            /* Newlib gives each worker its own stderr. Route this diagnostic
             * explicitly into the already synchronized bounded log queue. */
            if(sa_log_write && n>0)sa_log_write(line,(size_t)n<sizeof line?(size_t)n:sizeof line-1);
            else fprintf(stderr,"%s",line);
            report_at=now;mix_ticks=rpc_ticks=0;mixed=calls=0;
        }
        /* Wake immediately for an EE packet. Fixed 1ms sleeping can amplify
         * repeated native stream/preload polls into long stalls. */
        LightLock_Lock(&h->lock);
        int again=h->pending||h->stopping;
        if(!again)LightEvent_Clear(&h->wake);
        LightLock_Unlock(&h->lock);
        if(!again)LightEvent_WaitTimeout(&h->wake,1000000);
    }
}
/* Main thread owns both the mixer park and backend file lock here.
 * Release only file/map descriptors; IO/ring state and PCM queues survive. */
/* Keep RPC/state transitions alive while a short native startup transaction
 * installs stream key-on and its first volume. Do not consume source samples
 * between those packets. This differs from APT suspension, which parks RPC. */
void audio_host_3ds_control_batch(int enabled)
{
 AudioHost*h=live_audio;if(!h || !h->worker)return;
 LightLock_Lock(&h->lock);h->control_batch=enabled;if(enabled)h->probe_count=0;
 LightEvent_Signal(&h->wake);LightLock_Unlock(&h->lock);
}
void audio_host_3ds_release_files(void)
{
 AudioHost*h=live_audio;if(h)audio_hostio_close(&h->io);
}
void audio_host_3ds_suspend(int suspend)
{
 AudioHost*h=live_audio;if(!h || !h->worker)return;
 LightLock_Lock(&h->lock);LightEvent_Clear(&h->parked);h->suspended=suspend;LightEvent_Signal(&h->wake);LightLock_Unlock(&h->lock);
 if(suspend)LightEvent_Wait(&h->parked);
}
void audio_host_3ds_stop(void)
{
    AudioHost *h=live_audio;
    if(!h || !h->worker)return;
    LightLock_Lock(&h->lock);h->stopping=1;LightEvent_Signal(&h->wake);LightLock_Unlock(&h->lock);
    threadJoin(h->worker,UINT64_MAX);threadFree(h->worker);h->worker=NULL;
    fprintf(stderr,"Audio RPC waits: %llu calls, %llu ms total, %llu ms max\n",(unsigned long long)h->rpc_calls,(unsigned long long)h->rpc_ms,(unsigned long long)h->rpc_max);
    live_audio=NULL;
}
#endif

static void *host_alloc(void *u, size_t n) { (void)u; return calloc(1, n); }

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void wav_header(AudioHost *h)
{
    uint8_t w[44];
    uint32_t data = h->wav_frames * 4u;
    memcpy(w, "RIFF", 4); put32(w + 4, 36 + data); memcpy(w + 8, "WAVEfmt ", 8); put32(w + 16, 16);
    w[20] = 1; w[21] = 0; w[22] = 2; w[23] = 0; put32(w + 24, SPU2_RATE); put32(w + 28, SPU2_RATE * 4);
    w[32] = 4; w[33] = 0; w[34] = 16; w[35] = 0; memcpy(w + 36, "data", 4); put32(w + 40, data);
    fseek(h->wav, 0, SEEK_SET);
    fwrite(w, 1, sizeof w, h->wav);
    fseek(h->wav, 0, SEEK_END);
}

static void wav_sink(void *u, const int16_t *s, uint32_t n)
{
    AudioHost *h = (AudioHost *)u;
    fwrite(s, 4, n, h->wav);
    h->wav_frames += n;
}

AudioHost *audio_host_create(const char *disc_root, const char *wav_path,
                             void (*log)(void *user, int level, const char *fmt, ...), void *log_user)
{
    AudioHost *h = (AudioHost *)calloc(1, sizeof *h);
    if (!h) return 0;
    h->ram = (uint8_t *)calloc(1, SPU2_RAM_SIZE);
    if (!h->ram || audio_hostio_init(&h->io, disc_root) != 0) {
        free(h->ram);
        free(h);
        return 0;
    }
    spu2_init(&h->e, h->ram);
#ifdef HLE_3DS
    h->e.interp=SPU2_INTERP_GAUSSIAN;
#endif
    SnddConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    audio_hostio_bind(&h->io, &cfg.io);
#ifdef HLE_3DS
    hle_3ds_audio_io_wrap(&cfg.io);
#endif
    spu2_bind_sndd(&h->e, &cfg.spu, &h->a, 1);
    cfg.alloc = host_alloc;
    cfg.log = log;
    cfg.log_user = log_user;
    sndd_init(&h->a, &cfg);
    const char *mv = getenv("HLE_AUDIO_VOICES");     /* the PSP's voice mix limit (spu2_lite mix_limit) */
    if (mv && *mv) h->e.mix_limit = (uint32_t)atoi(mv);
    if (wav_path && *wav_path && (h->wav = fopen(wav_path, "wb")) != 0) {
        wav_header(h);
        h->e.sink = wav_sink;
        h->e.sink_user = h;
    }
#ifdef HLE_3DS
    if (hle_3ds_audio_init()) {
        h->e.sink = hle_3ds_audio_sink;
        h->e.sink_user = NULL;
        LightLock_Init(&h->lock);LightEvent_Init(&h->reply,RESET_STICKY);LightEvent_Init(&h->wake,RESET_STICKY);LightEvent_Init(&h->parked,RESET_STICKY);
        int core;
        h->worker=sa_worker_create(audio_worker,h,65536,0x2d,&core);
        if(h->worker) {
            live_audio=h;
            fprintf(stderr,"Audio mixer: DSP queue paced 48kHz worker, priority 0x2d, core %d\n",core);
        } else fprintf(stderr,"Audio mixer thread unavailable; real-time RPC fallback\n");
    }
#endif
    /* the RPC stream as the driver saw it - "XAR1", then per call u32 fno, ssize, rsize, frame_ms + the send bytes -
       replayed by the audio bench (engine cost, bit-exactness of engine changes: reply and 48 kHz mix checksums) */
    const char *rp = getenv("HLE_AUDIO_REC");
    if (rp && *rp && (h->rec = fopen(rp, "wb")) != 0) fwrite("XAR1", 1, 4, h->rec);
    return h;
}

static void rec_call(AudioHost *h, uint32_t fno, const void *send, uint32_t ssize, uint32_t rsize, uint32_t ms)
{
    uint32_t hd[4] = {fno, ssize, rsize, ms};
    fwrite(hd, 4, 4, h->rec);
    if (ssize) fwrite(send, 1, ssize, h->rec);
}

int audio_host_rpc(AudioHost *h, uint32_t fno, const void *send, uint32_t ssize, void *recv, uint32_t rsize,
                   uint64_t now_us)
{
#ifdef HLE_3DS
    if(h->worker) {
        uint64_t began=osGetTime();
        int frame = fno == 1 && send && recv &&
                    ssize == SNDD_PACKET_SIZE && rsize == SNDD_PACKET_SIZE;
        LightLock_Lock(&h->lock);
        if (h->pending) {
            /* A timed-out frame is still owned by the mixer. Do not queue
             * more work or wait again until it has published its reply. */
            LightLock_Unlock(&h->lock);
            return -1;
        }
        LightEvent_Clear(&h->reply);
        if (frame) memcpy(h->request,send,ssize);
        h->fno=fno;h->send=frame?h->request:send;h->ssize=ssize;
        h->recv=frame?h->response:recv;h->rsize=rsize;h->pending=1;
        LightEvent_Signal(&h->wake);
        LightLock_Unlock(&h->lock);
        if (frame) {
            LightEvent_WaitTimeout(&h->reply,3000000000LL);
            LightLock_Lock(&h->lock);
            int busy=h->pending;
            if (!busy) memcpy(recv,h->response,rsize);
            LightLock_Unlock(&h->lock);
            if (busy) return -1;
        } else {
            LightEvent_Wait(&h->reply);
        }
        uint64_t elapsed=osGetTime()-began;
        audio_host_wait_observed(elapsed*1000u);
        ++h->rpc_calls;h->rpc_ms+=elapsed;if(elapsed>h->rpc_max)h->rpc_max=elapsed;
        if(elapsed>=100)fprintf(stderr,"Slow audio RPC: fno=%u, %llu ms, request=%u bytes\n",(unsigned)fno,(unsigned long long)elapsed,(unsigned)ssize);
        return h->result;
    }
    if(h->e.sink==hle_3ds_audio_sink) now_us=osGetTime()*1000;
#endif
    uint32_t ms = 0;
    if (fno == 1) {
        if (!h->started) { h->started = 1; h->last_us = now_us; }
        uint64_t d = now_us > h->last_us ? now_us - h->last_us : 0;
#ifdef HLE_3DS
        /* Discard wall-clock backlog after suspend/loading instead of mixing
         * seconds of stale audio in the first interactive frame. */
        if (d > 120000u) { d = 120000u; h->last_us = now_us - d; }
#endif
        if (d > 10000000u) d = 10000000u;                    /* clamp pauses to 10 s of rendering */
        ms = (uint32_t)(d / 1000u);
        h->last_us += (uint64_t)ms * 1000u;
        if (now_us > h->last_us + 10000000u) h->last_us = now_us;
    }
    if (h->rec) rec_call(h, fno, send, ssize, rsize, ms);
    return sndd_rpc(&h->a, fno, (const uint8_t *)send, ssize, (uint8_t *)recv, rsize, ms);
}

SndDrv *audio_host_model(AudioHost *h) { return &h->a; }

void audio_host_destroy(AudioHost *h)
{
    if (!h) return;
#ifdef HLE_3DS
    if(live_audio==h)audio_host_3ds_stop();
#endif
    if (h->rec) fclose(h->rec);
    if (h->wav) {
        wav_header(h);
        fclose(h->wav);
    }
#ifdef HLE_3DS
    hle_3ds_audio_io_shutdown();
#endif
    audio_hostio_close(&h->io);
    free(h->ram);
    free(h);
}
