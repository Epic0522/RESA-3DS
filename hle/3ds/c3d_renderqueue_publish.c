/* Keep the pinned render queue and its normal API. Serialize final publication
 * with its completion callback, so an already-running queue can accept the
 * final tail/LCD transfers without a CPU wait before FrameEnd. */
#include "internal.h"
#include <c3d/base.h>
#include <c3d/renderqueue.h>
static void sa_queue_set_callback(gxCmdQueue_s*,void(*)(gxCmdQueue_s*),void*);
#define gxCmdQueueSetCallback(q,cb,u) sa_queue_set_callback(q,cb,u)
#include "renderqueue.c"
#undef gxCmdQueueSetCallback

static LightLock final_publish_lock=1;
static void sa_queue_complete(gxCmdQueue_s*q)
{
    /* libctru releases its queueLock before invoking this callback. The main
     * thread holds this lock only during non-waiting FrameEnd publication. */
    LightLock_Lock(&final_publish_lock);
    /* A completion from an earlier prefix may have been waiting while the
     * CPU appended the tail. Only a completely drained final queue may swap.
     * Preserve the SDK's in-frame synchronous-transfer callback handling. */
    if(inFrame || inSafeTransfer || q->lastEntry==q->numEntries)
        onQueueFinish(q);
    LightLock_Unlock(&final_publish_lock);
}
static void sa_queue_set_callback(gxCmdQueue_s*q,void(*cb)(gxCmdQueue_s*),void*u)
{
    (gxCmdQueueSetCallback)(q,cb==onQueueFinish?sa_queue_complete:cb,u);
}
void hle_c3d_frame_end_async(u8 flags)
{
    LightLock_Lock(&final_publish_lock);
    C3D_FrameEnd(flags);
    LightLock_Unlock(&final_publish_lock);
}
