/* OS worker owns file IO and private staging. A matching poll publishes bytes
 * to the IOP destination; abandoned requests never overwrite reused guest RAM.
 * Completed abandoned slots are reclaimable. No driver callbacks on worker. */
#include <3ds.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "hle_audio_io_3ds.h"
#include "sa_worker_core.h"
#define JOBS 8
static SnddIo backend;
static LightLock queue_lock, file_lock;
static LightEvent completed;
static Thread worker;
static Handle work;
static int stopping;
static struct {
    int state, result; /* 0 free, 1 queued/reading, 2 published */
    char path[160];
    uint32_t offset, size;
    void *dst;
    uint8_t *data;
    uint32_t capacity;
    uint64_t age;
} jobs[JOBS];
static unsigned queue[JOBS], rd, wr;
static uint64_t request_age;
/* Disc files are immutable during a session. Size hits must not wait behind
 * an unrelated background audio read holding file_lock. */
static struct {char path[160];uint32_t size;} sizes[96];
static unsigned nsizes,size_cursor;
static uint64_t size_hits,size_misses,size_wait_max;

static void reader(void *unused)
{
    (void)unused;
    for (;;) {
        svcWaitSynchronization(work, INT64_MAX);
        LightLock_Lock(&queue_lock);
        if (stopping) {
            for (unsigned i = 0; i < JOBS; ++i) if (jobs[i].state == 1) {
                jobs[i].result = SNDD_IO_ERROR; jobs[i].state = 2;
            }
            LightEvent_Signal(&completed);
            LightLock_Unlock(&queue_lock);
            return;
        }
        if (rd == wr) { LightLock_Unlock(&queue_lock); continue; }
        unsigned i = queue[rd++ % JOBS];
        LightLock_Unlock(&queue_lock);
        LightLock_Lock(&file_lock);
        int result = backend.read(backend.user, jobs[i].path, jobs[i].offset, jobs[i].data, jobs[i].size);
        LightLock_Unlock(&file_lock);
        /* The wrapped file backend is synchronous; no pending destination is
         * published as complete even if a future backend violates that contract. */
        if (result == SNDD_IO_PENDING) result = SNDD_IO_ERROR;
        LightLock_Lock(&queue_lock);
        jobs[i].result = result;
        jobs[i].state = 2;
        LightEvent_Signal(&completed);
        LightLock_Unlock(&queue_lock);
    }
}

static int read_async(void *unused, const char *path, uint32_t offset, void *dst, uint32_t size)
{
    (void)unused;
    if (strlen(path) >= sizeof jobs[0].path) return SNDD_IO_ERROR;
    LightLock_Lock(&queue_lock);
    if (stopping) { LightLock_Unlock(&queue_lock); return SNDD_IO_ERROR; }
    int slot = -1, retired = -1;
    for (unsigned i = 0; i < JOBS; ++i) {
        if (!jobs[i].state) { if (slot < 0) slot = (int)i; continue; }
        if(jobs[i].state==2 && (retired<0 || jobs[i].age<jobs[retired].age))retired=(int)i;
        if (jobs[i].offset != offset || jobs[i].size != size || jobs[i].dst != dst || strcmp(jobs[i].path, path)) continue;
        int result = SNDD_IO_PENDING;
        if (jobs[i].state == 2) { result = jobs[i].result; if(result==SNDD_IO_OK)memcpy(dst,jobs[i].data,size); jobs[i].state = 0; }
        LightLock_Unlock(&queue_lock);
        return result;
    }
    if(slot<0)slot=retired; /* Abandoned completed requests must not exhaust the queue. */
    if (slot < 0) { LightLock_Unlock(&queue_lock); return SNDD_IO_PENDING; }
    if(size>jobs[slot].capacity){
        void *data=realloc(jobs[slot].data,size);
        if(!data){LightLock_Unlock(&queue_lock);return SNDD_IO_ERROR;}
        jobs[slot].data=data;jobs[slot].capacity=size;
    }
    jobs[slot].age=++request_age;
    strcpy(jobs[slot].path, path);
    jobs[slot].offset = offset; jobs[slot].size = size; jobs[slot].dst = dst;
    jobs[slot].state = 1;
    queue[wr++ % JOBS] = (unsigned)slot;
    LightLock_Unlock(&queue_lock);
    s32 previous;
    svcReleaseSemaphore(&previous, work, 1);
    return SNDD_IO_PENDING;
}

static int size_sync(void *unused, const char *path, uint32_t *size)
{
    (void)unused;
    LightLock_Lock(&queue_lock);
    for(unsigned i=0;i<nsizes;++i)if(!strcmp(path,sizes[i].path)){
        *size=sizes[i].size;++size_hits;LightLock_Unlock(&queue_lock);return SNDD_IO_OK;
    }
    ++size_misses;LightLock_Unlock(&queue_lock);
    uint64_t start=svcGetSystemTick();
    LightLock_Lock(&file_lock);
    int result = backend.size(backend.user, path, size);
    LightLock_Unlock(&file_lock);
    uint64_t us=(svcGetSystemTick()-start)*1000000u/SYSCLOCK_ARM11;
    if(us>size_wait_max)size_wait_max=us;
    if(result==SNDD_IO_OK && strlen(path)<sizeof sizes[0].path){
        LightLock_Lock(&queue_lock);
        unsigned i=nsizes<96?nsizes++:size_cursor++%96;
        strcpy(sizes[i].path,path);sizes[i].size=*size;LightLock_Unlock(&queue_lock);
    }
    if(us>=100000)fprintf(stderr,"Slow audio metadata: %s %llu us\n",path,(unsigned long long)us);
    return result;
}

/* The PS2 stream refill owns a half of the SPU ring until it returns.
 * Advancing the emulated sound clock across a delayed refill wraps into stale
 * ADPCM. Hold that clock, keep servicing IOP/IO, and resume from the same sample.
 * This applies to every STREAMS container, not a particular station or mission. */
int hle_3ds_audio_stream_pending(void)
{
 if(!worker)return 0;
 int pending=0;
 LightLock_Lock(&queue_lock);
 for(unsigned i=0;i<JOBS;i++)if(jobs[i].state==1 && strstr(jobs[i].path,"STREAMS")){pending=1;break;}
 LightLock_Unlock(&queue_lock);
 return pending;
}

/* Mixer is already parked. Taking the backend lock waits for the one active
 * file operation, and keeps queued reads out of FS throughout the applet. */
void hle_3ds_audio_io_suspend(int suspend)
{
 static int held;
 if(!worker)return;
 if(suspend&&!held){LightLock_Lock(&file_lock);held=1;}
 else if(!suspend&&held){held=0;LightLock_Unlock(&file_lock);}
}

static void wait_read(void *unused)
{
    (void)unused;
    LightLock_Lock(&queue_lock);
    unsigned pending = 0;
    for (unsigned i = 0; i < JOBS; ++i) {
        /* Completed requests may have been abandoned; wait for an active read. */
        pending += jobs[i].state == 1;
    }
    if (!pending || stopping) { LightLock_Unlock(&queue_lock); return; }
    LightEvent_Clear(&completed);
    LightLock_Unlock(&queue_lock);
    LightEvent_Wait(&completed);
}

int hle_3ds_audio_io_wrap(SnddIo *io)
{
    if (worker || !io || !io->read || !io->size) return 0;
    backend = *io;
    nsizes=size_cursor=0;size_hits=size_misses=size_wait_max=0;
    memset(jobs, 0, sizeof jobs); rd = wr = 0; stopping = 0;request_age=0;
    LightLock_Init(&queue_lock); LightLock_Init(&file_lock);
    LightEvent_Init(&completed, RESET_STICKY);
    Result rc = svcCreateSemaphore(&work, 0, JOBS + 1);
    int core=-2;
    if (R_SUCCEEDED(rc)) worker = sa_worker_create(reader, NULL, 32768, 0x2c, &core);
    if (R_FAILED(rc) || !worker) {
        if (work) svcCloseHandle(work);
        work = 0;
        fprintf(stderr, "Audio reader unavailable; synchronous IO fallback\n");
        return 0;
    }
    io->user = NULL; io->read = read_async; io->size = size_sync; io->wait = wait_read;
    fprintf(stderr, "Audio reader: eight requests, cooperative IOP waits, core %d\n",core);
    return 1;
}

void hle_3ds_audio_io_shutdown(void)
{
    if (!worker) return;
    LightLock_Lock(&queue_lock); stopping = 1; LightLock_Unlock(&queue_lock);
    s32 previous; svcReleaseSemaphore(&previous, work, 1);
    threadJoin(worker, UINT64_MAX);
    threadFree(worker); worker = NULL;
    for(unsigned i=0;i<JOBS;i++){free(jobs[i].data);jobs[i].data=NULL;jobs[i].capacity=0;}
    svcCloseHandle(work); work = 0;
    fprintf(stderr,"Audio metadata: %llu cached, %llu misses, %llu us max wait\n",
        (unsigned long long)size_hits,(unsigned long long)size_misses,(unsigned long long)size_wait_max);
}
