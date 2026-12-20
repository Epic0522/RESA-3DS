/* Match the trilogy's four-resource batches for ordinary gameplay streaming.
 * Keep PAL's 16-slot channel layout, native completion and mandatory loads. */
#include "hle.h"
#include "hle_hitch.h"
static unsigned ordinary_stream_scope;
static double stream_began;
static unsigned stream_work;
static uint64_t stream_iteration=~0ull;
static double stream_previous,stream_budget=0.004,stream_spent,stream_recover_until;
static int stream_was_restricted;
extern void fn_002c3df0__guest(R5900Ctx *);
HLE(002c3df0)
{
    uint64_t loader_began=hle_hitch_now_us();
    if(!ordinary_stream_scope){
        stream_began=hle_host_seconds();
        if(stream_iteration!=hle_mainloop_iters){
            double interval=stream_began-stream_previous;
            /* Preserve full throughput at25fps. Under frame pressure, yield
             * optional conversions after2ms; never interrupt one resource. */
            uint32_t gp=c->r[28].w[0];
            int restricted=gb(0x7005a0+104)||gb(gp+6572)||gb(gp+3424)||gb(gp+3980);
            if((stream_previous>0&&interval>=0.150)||(stream_was_restricted&&!restricted))stream_recover_until=stream_began+.75;
            stream_was_restricted=restricted;
            stream_budget=stream_began<stream_recover_until?.001:
                stream_previous>0&&interval>.048?.002:.004;
            stream_previous=stream_began;stream_iteration=hle_mainloop_iters;stream_spent=0;stream_work=0;
        }
    }
    ++ordinary_stream_scope;
    fn_002c3df0__guest(c);
    --ordinary_stream_scope;
    if(!ordinary_stream_scope)stream_spent+=hle_host_seconds()-stream_began;
    if(!ordinary_stream_scope)hle_hitch_us[HITCH_LOADER]+=hle_hitch_now_us()-loader_began;
}
unsigned hle_3ds_stream_batch_limit(R5900Ctx *c)
{
    uint32_t gp=c->r[28].w[0];
    if(!ordinary_stream_scope || !hle_mainloop_iters || gb(0x7005a0+104) ||
       gb(gp+6572) || gb(gp+3424) || gb(gp+3472))return 16;
    return hle_host_seconds()<stream_recover_until?2:4;
}

/* Priority-request count gp+3384 does not mean synchronous loading. Native
 * request ordering still selects priority IDs first; gp+3472 owns mandatory
 * synchronous completion. Priority traffic must not disable the whole budget. */

/* Yield between complete resources, never inside TXD/model conversion. Keep
 * channel IDs, offsets and buffer owned until the remaining IDs are consumed. */
int hle_3ds_stream_defer(R5900Ctx*c,uint32_t ids,uint32_t state,unsigned next,int32_t processed)
{
 if(hle_3ds_stream_batch_limit(c)>4||gw(state)==2)return 0;
 if(processed>=0)++stream_work;
 if(!stream_work||stream_spent+hle_host_seconds()-stream_began<stream_budget)return 0;
 for(unsigned i=next;i<16;i++)if((int32_t)gw(ids+4*i)>=0){
  sw_(state,1);return 1; /* read complete, conversion pending; buffer retained */
 }
 return 0;
}

/* Normal surrounding-sector prefetch is independent of the far clip. Keep
 * forced/mission flags, loading, pause and cutscene requests at stock radius.
 * Collision, visible renderer requests and LOD requests are separate paths. */
float hle_3ds_stream_radius(R5900Ctx *c,float radius,uint32_t flags)
{
 uint32_t gp=c->r[28].w[0];
 if(flags || !hle_mainloop_iters || gb(0x7005a0+104) || gb(gp+6572) ||
    gb(gp+3980) || gb(gp+3424) || gb(gp+3472) || gw(gp+3384))return radius;
 static int reported;
 if(!reported){reported=1;LOG("3DS optional model preload: 60%% radius (80->48m / 40->24m); forced/collision/visible/LOD requests unchanged\n");}
 return radius*0.60f;
}
