/* Test-only, SLES-52541 2.01. All offsets are relative to the mission base.
 * The caller still executes every original instruction exactly once. */
#include <math.h>
#ifndef QA_LOG
#define QA_LOG "sdmc:/3ds/resa/mission-qa.log"
#endif
#define G(offset) gw(0x6b2870u+(offset))
#define L(index) gw(0x6f4720u+4*(index))
static struct {
    uint32_t thread,base,mission,progress,progress0,at,boarded,sent,accepted,stage;
    uint64_t last,seen,phase_start,started;
    unsigned stop,registered,credit,cleanup,failed,target,doors,gate_tries,shot_at;
    unsigned fork,box,box_handle,seen_boxes,loads,gate,attempt,high,axis;
    float initial_z,initial_tip_z;
} qa;
static void qa_event(const char *message,unsigned a,unsigned b){
    FILE *f=fopen(QA_LOG,"a");
    if(f){
        fprintf(f,"%llu id=%u ip=%u ms=%llu %s %u %u\n",(unsigned long long)hle_mainloop_iters,
                qa.mission,qa.at,(unsigned long long)(osGetTime()-qa.started),
                message,a,b);
        if(ferror(f))qa.stop=1;
        if(fclose(f))qa.stop=1;
    }else qa.stop=1;
    qa.last=hle_mainloop_iters;
}
static void qa_stop(const char *why){
    if(!qa.stop)qa_event(why,qa.stage,qa.fork);
    qa.stop=1;qa.axis=0;
}
void sa_qa_pad(uint8_t *sticks,uint32_t k){
    if(!qa.thread||qa.stop)return;
    if((k&(KEY_L|KEY_R|KEY_DDOWN))==(KEY_L|KEY_R|KEY_DDOWN)){
        qa_stop("CANCELLED");return;
    }
    if(qa.axis && hle_mainloop_iters-qa.seen<3 && !sa_pad_menu_active())
        sticks[1]=(uint8_t)(qa.axis-1);
}
#include "native.h"
#include "fork.h"
static void accept_leg(unsigned id){
    if(!(qa.sent&(1u<<id))){qa_stop("UNVERIFIED arrival without test transport");return;}
    if(!(qa.accepted&(1u<<id)))qa_event("native arrival branch",id,qa.sent);
    qa.accepted|=1u<<id;
}
static void short_chase(R5900Ctx*c,unsigned ped){
    if(!qa.target && QC(0x056d,QI(ped)) && !QC(0x0118,QI(ped))){
        QC(0x0223,QI(ped),QI(0));
        qa.target=1;
        qa_event("assisted chase end; combat not tested",ped,0);
    }
}
static void smoke(R5900Ctx*c,unsigned at){
    if(at==2316)board(c,L(34),1);
    if(at==3027)travel(c,0,L(34),(QaPoint){2514.34f,-1411.93f,27.41f},L(35),0);
    if(at==3072 && driver(c,L(34)) && seated(c,L(35),L(34)))accept_leg(0);
    if(at==4141 && qa.accepted==1)short_chase(c,L(41));
    if(at==5041 && qa.target)qa.stage=1;
}
static void og_loc(R5900Ctx*c,unsigned at){
    if(at==1696)board(c,L(37),1);
    if(at==2564)travel(c,0,L(37),(QaPoint){1532.8f,-1672.9f,12.4f},G(536),G(540));
    if(at==2617 && driver(c,L(37)) && seated(c,G(536),L(37)) && seated(c,G(540),L(37)))accept_leg(0);
    if(at==3958 && qa.accepted==1 && seated(c,G(552),L(37)))
        travel(c,1,L(37),(QaPoint){2454.4f,-1284.5f,22.7f},G(536),G(540));
    if(at==4041 && driver(c,L(37)) && seated(c,G(536),L(37)) && seated(c,G(540),L(37)) && seated(c,G(552),L(37)))accept_leg(1);
    if(at==5705 && qa.accepted==3 && !(qa.sent&4) && QC(0x044b,QI(G(28)))){
        QC(0x00a1,QI(G(28)),qf(2468.8f),qf(-1278.2f),qf(29.1f));
        qa.sent|=4;qa_event("moved to door",0,0);
    }
    if(at==5749)accept_leg(2);
    if((at==9607 || at==10479) && qa.accepted==7 && live_car(c,L(35))){
        unsigned leg=at==9607?4:5;
        if(!(qa.sent&(1u<<leg))){
            QaPoint behind=offset_car(c,L(35),-9.0f);
            if(behind.x>2000 && behind.x<3000 && behind.y< -900 && behind.y> -1700)
                travel(c,leg,L(36),behind,G(552),0);
        }
    }
    if(at==9650)qa.stage|=1;
    if(at==10599 && qa.accepted==7 && driver(c,L(36)) && seated(c,G(552),L(36))){
        qa.stage|=2;
        short_chase(c,L(34));
    }
    if(at==18369 && qa.target)qa.stage|=4;
    if(at==21250 && qa.accepted==7 && !(qa.sent&8)){
        QaPoint dest={783.2f,-1630.3f,12.2f};
        if(QC(0x044b,QI(G(28))) && QC(0x044b,QI(G(552)))){
            QC(0x03cb,QXYZ(dest));
            QC(0x00a1,QI(G(28)),QXYZ(dest));dest.x+=1.7f;
            QC(0x00a1,QI(G(552)),QXYZ(dest));qa.sent|=8;
            qa_event("moved group on foot",0,0);
        }else if(QC(0x00df,QI(G(28)))){
            QC(0x03c0,QI(G(28)),QO(0));unsigned car=out[0];
            travel(c,3,car,dest,G(552),0);
        }
    }
    if(at==21356)accept_leg(3);
}
static int qa_evidence(void){
    if(qa.mission==26)return qa.accepted==3 && qa.doors==3 && qa.loads==6 && qa.stage;
    if(qa.mission==27)return qa.accepted==15 && qa.stage==7;
    if(qa.mission==28)return qa.accepted==1 && qa.stage;
    return 0;
}
static void qa_end(void){
    int native=qa.registered && qa.credit && qa.cleanup && !qa.failed &&
        G(1652)==0 && G(qa.progress)==qa.progress0+1;
    qa_event(native && !qa.stop && qa_evidence()?"PASS assisted checkpoints":
             qa.failed?"FAIL mission":"INCOMPLETE",qa.accepted,qa.loads);
    memset(&qa,0,sizeof qa);
}
static void qa_before(R5900Ctx*c){
    uint32_t s=c->r[4].w[0],ip=gw(s+20),base=gw(s+16),at=ip-base;
    if(!gb(s+220) || base!=0x6e3998u || at>=69000u)return;
    if(at==11 && gh(ip)==0x0050 && gh(base)==0x03a4){
        uint32_t hash=2166136261u;
        for(unsigned i=0;i<47;i++)hash=(hash^gb(base+i))*16777619u;
        unsigned id=hash==0x20d53e7fu?26:hash==0xee10eeedu?27:hash==0x0829bfc1u?28:0;
        if(qa.thread)qa_event("INCOMPLETE thread replaced",0,0);
        memset(&qa,0,sizeof qa);
        if(!id)return;
        qa.thread=s;qa.base=base;qa.mission=id;qa.started=osGetTime();
        qa.progress=id==26?1828:1832;qa.progress0=G(qa.progress);
        qa_event("START",qa.progress0,0);
    }
    if(qa.thread!=s || qa.base!=base)return;
    qa.seen=hle_mainloop_iters;
    qa.at=at;
    unsigned op=gh(ip);
    if(op==0x00ba && !memcmp(gptr(ip+3,6),"M_FAIL",6)){
        qa.failed=1;qa_stop("native failure");
    }
    if(op==0x0318){
        const char *key=qa.mission==26?"RYDER_2":qa.mission==27?"SMOKE_1":"SMOKE_2";
        qa.registered=gb(ip+2)==9 && !memcmp(gptr(ip+3,7),key,7);
        qa_event("registration",qa.registered,qa.loads);
    }
    if(op==0x030c && qa.registered)qa.credit=1;
    if(op==0x00d8 && qa.credit)qa.cleanup=1;
    if(qa.stop || qa.registered || qa.failed)return;
    if(hle_mainloop_iters-qa.last>2700){qa_stop("TIMEOUT no checkpoint");return;}
    if(qa.mission==26)ryder(c,at);
    if(qa.mission==27)og_loc(c,at);
    if(qa.mission==28)smoke(c,at);
}
