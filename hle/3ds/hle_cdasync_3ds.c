/* PSP disc_async protocol on 3DS: queue Read, poll 255 until published,
 * wait on Sync. Guest destination lifetime is owned by the channel protocol. */
#include <3ds.h>
#include <stdatomic.h>
#include <stdlib.h>
#include "hle.h"
#include "hle_hitch.h"
#include "sa_worker_core.h"

#define CHANNELS 8
static LightLock disc_lock, queue_lock;
static int locks_ready, unavailable;
static Handle work;
static Thread worker;
static atomic_int stopping;
static struct { atomic_int busy; uint32_t lsn,n; void *dst; LightEvent done; } jobs[CHANNELS];
static unsigned queue[CHANNELS], read_pos,write_pos;
static atomic_uint errors,completed;
/* Only the guest/main thread updates wait metrics; report follows shutdown. */
static uint64_t sync_waits,sync_wait_ms,sync_max_ms;
int hle_disc_read_lsn_quiet(uint32_t,uint32_t,void *);

static void init_locks(void)
{
    /* Called by the sole guest thread before any reader is created. */
    if(!locks_ready) { LightLock_Init(&disc_lock); LightLock_Init(&queue_lock); locks_ready=1; }
}
void hle_plat_disc_lock(void) { init_locks(); LightLock_Lock(&disc_lock); }
void hle_plat_disc_unlock(void) { LightLock_Unlock(&disc_lock); }

static void reader(void *unused)
{
    (void)unused;
    for(;;) {
        svcWaitSynchronization(work,INT64_MAX);
        LightLock_Lock(&queue_lock);
        if(atomic_load(&stopping)) {
            /* No guest code resumes after shutdown. Finish only the current
               OS read; queued resources need not delay system exit. */
            read_pos=write_pos;
            for(unsigned i=0;i<CHANNELS;i++) {
                atomic_store_explicit(&jobs[i].busy,0,memory_order_release);
                LightEvent_Signal(&jobs[i].done);
            }
            LightLock_Unlock(&queue_lock);
            return;
        }
        if(read_pos==write_pos) {
            int stop=atomic_load(&stopping);
            LightLock_Unlock(&queue_lock);
            if(stop) return;
            continue;
        }
        unsigned ch=queue[read_pos++ % CHANNELS];
        LightLock_Unlock(&queue_lock);
        if(hle_disc_read_lsn_quiet(jobs[ch].lsn,jobs[ch].n,jobs[ch].dst)) atomic_fetch_add(&errors,1);
        atomic_fetch_add(&completed,1);
        LightLock_Lock(&queue_lock);
        atomic_store_explicit(&jobs[ch].busy,0,memory_order_release);
        LightEvent_Signal(&jobs[ch].done);
        LightLock_Unlock(&queue_lock);
    }
}
void hle_3ds_disc_shutdown(void)
{
    if(!worker) return;
    atomic_store(&stopping,1);
    s32 previous;
    svcReleaseSemaphore(&previous,work,1);
    threadJoin(worker,UINT64_MAX);
    threadFree(worker); worker=NULL;
    svcCloseHandle(work);work=0;
}
static int ready(void)
{
    if(unavailable || atomic_load(&stopping) || !hle_mainloop_iters) return 0;
    if(worker) return 1;
    init_locks();
    for(unsigned i=0;i<CHANNELS;i++) LightEvent_Init(&jobs[i].done,RESET_STICKY);
    Result rc=svcCreateSemaphore(&work,0,CHANNELS+1);
    int core=-2;
    if(R_SUCCEEDED(rc)) worker=sa_worker_create(reader,NULL,32768,0x2f,&core);
    if(R_FAILED(rc) || !worker) {
        if(work) { svcCloseHandle(work);work=0; }
        unavailable=1;
        LOG("3DS disc async unavailable (semaphore %08lx); synchronous fallback\n",(unsigned long)rc);
        return 0;
    }
    atexit(hle_3ds_disc_shutdown);
    LOG("3DS disc async active: core %d, eight channels, 64 KiB locked read slices, bounded file cache, Read queues / GetStatus polls / Sync waits\n",core);
    return 1;
}
void hle_cdasync_sync(uint32_t ch)
{
    if(ch>=CHANNELS || !worker) return;
    if(!atomic_load_explicit(&jobs[ch].busy,memory_order_acquire)) return;
    uint64_t began=osGetTime();
    uint64_t hitch_began=hle_hitch_now_us();
    do { LightEvent_Wait(&jobs[ch].done); }
    while(atomic_load_explicit(&jobs[ch].busy,memory_order_acquire));
    uint64_t elapsed=osGetTime()-began;
    hle_hitch_us[HITCH_DWAIT]+=hle_hitch_now_us()-hitch_began;
    ++sync_waits;sync_wait_ms+=elapsed;
    if(elapsed>sync_max_ms)sync_max_ms=elapsed;
}
int hle_cdasync_read(uint32_t ch,uint32_t lsn,uint32_t n,void *dst)
{
    if(ch>=CHANNELS || !ready()) return 0;
    hle_cdasync_sync(ch);
    LightLock_Lock(&queue_lock);
    LightEvent_Clear(&jobs[ch].done);
    jobs[ch].lsn=lsn;jobs[ch].n=n;jobs[ch].dst=dst;
    atomic_store(&jobs[ch].busy,1);
    queue[write_pos++ % CHANNELS]=ch;
    LightLock_Unlock(&queue_lock);
    s32 previous;svcReleaseSemaphore(&previous,work,1);
    return 1;
}
int hle_cdasync_status(uint32_t ch)
{
    return ch<CHANNELS && atomic_load_explicit(&jobs[ch].busy,memory_order_acquire) ? 255 : 0;
}
void hle_cdasync_report(void)
{
    LOG("3DS disc async: %u completed, %u read errors; %s\n",atomic_load(&completed),atomic_load(&errors),
        worker ? "active" : unavailable ? "fallback" : "not started");
    LOG("3DS disc async waits: %llu blocking Sync calls, %llu ms total, %llu ms max\n",
        (unsigned long long)sync_waits,(unsigned long long)sync_wait_ms,(unsigned long long)sync_max_ms);
}
