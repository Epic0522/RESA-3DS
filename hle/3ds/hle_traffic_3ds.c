/* PAL CCarGenerator::Process: nearby fixed models get bounded priority.
 * Native cooldown, switch-off, blockage and ownership checks still run. */
#include "hle.h"
#include <stdint.h>
extern void fn_00295d40__guest(R5900Ctx *);
static uint64_t generator_iteration=~0ull;
static unsigned generator_requests;
static int valid(uint32_t p,unsigned n){return p && p<hle_ram_end && n<=hle_ram_end-p;}
HLE(00295d40)
{
    uint32_t gen=c->r[4].w[0],gp=c->r[28].w[0];
    unsigned added=0;
    if(generator_iteration!=hle_mainloop_iters){generator_iteration=hle_mainloop_iters;generator_requests=0;}
    if(valid(gen,32) && gb(gen+29) && !gb(gp+3980)){
        int model=(int16_t)gh(gen);
        unsigned focus=gb(gp+2436);
        uint32_t ped=focus<2 ? gw(0x70a260+444*focus) : 0;
        uint32_t matrix=valid(ped,24) ? gw(ped+20) : 0;
        uint32_t pos=matrix ? matrix+48 : ped+4;
        if(model>=400 && model<=611 && ped && valid(pos,12)){
            float dx=(int16_t)gh(gen+4)/8.0f-u2f(gw(pos));
            float dy=(int16_t)gh(gen+6)/8.0f-u2f(gw(pos+4));
            float dz=(int16_t)gh(gen+8)/8.0f-u2f(gw(pos+8));
            if(dx*dx+dy*dy<80.0f*80.0f && dz>-40 && dz<40){
                /* Preserve the native wait-until-far flag: cars cannot pop
                 * back immediately after being stolen or a blocked attempt. */
                unsigned flags=gb(gen+13);
                unsigned wanted=2; /* high priority removes the spawn-ring gate */
                if(gw(gp+884)<8)wanted|=16; /* reserve up to 8 parked slots */
                added=wanted & ~flags;
                sb_(gen+13,flags|added);
                if((int16_t)gh(gen+24)==-1 && gh(gen+26) && !(flags&1) &&
                   gw(gp+2340)>=gw(gen+20)){
                    /* PS2 flags differ from PC: KEEP=0x20, PRIORITY=0x40.
                     * Request asynchronously; never force a LoadAll here. */
                    unsigned state=gb(0x7c4906+12*model);
                    if((state&7)!=1 && !(state&0x40) && generator_requests<2){
                        ++generator_requests;
                        R5900Ctx saved=*c;
                        hle_call(c,0x2c1620,2,model,0x60);
                        *c=saved;
                    }
                }
            }
        }
    }
    fn_00295d40__guest(c);
    if(added)sb_(gen+13,gb(gen+13)&~added);
}

/* LCS's random-car occupant budget: no AI or animation scheduling changes.
 * PAL RenderDriverAndPassengers is 179040 (driver +1128, 8 seats +1132,
 * ped state +1384 == 50, Render virtual +80); created-by +1196 is written
 * directly from CVehicle's constructor argument. */
#include <math.h>
float sa_occupant_opacity=1.0f;
static int enclosed_car(unsigned model){
 switch(model){
 case 400:
 case 401:
 case 402:
 case 403:
 case 404:
 case 405:
 case 407:
 case 408:
 case 409:
 case 410:
 case 411:
 case 412:
 case 413:
 case 414:
 case 415:
 case 416:
 case 418:
 case 419:
 case 420:
 case 421:
 case 422:
 case 423:
 case 424:
 case 426:
 case 427:
 case 428:
 case 429:
 case 431:
 case 432:
 case 433:
 case 434:
 case 436:
 case 437:
 case 438:
 case 439:
 case 440:
 case 441:
 case 442:
 case 443:
 case 445:
 case 451:
 case 455:
 case 456:
 case 457:
 case 458:
 case 459:
 case 466:
 case 467:
 case 470:
 case 474:
 case 475:
 case 477:
 case 478:
 case 479:
 case 480:
 case 482:
 case 483:
 case 485:
 case 486:
 case 489:
 case 490:
 case 491:
 case 492:
 case 494:
 case 495:
 case 496:
 case 498:
 case 499:
 case 500:
 case 502:
 case 503:
 case 504:
 case 505:
 case 506:
 case 507:
 case 508:
 case 514:
 case 515:
 case 516:
 case 517:
 case 518:
 case 524:
 case 525:
 case 526:
 case 527:
 case 528:
 case 529:
 case 530:
 case 531:
 case 532:
 case 533:
 case 534:
 case 535:
 case 536:
 case 540:
 case 541:
 case 542:
 case 543:
 case 544:
 case 545:
 case 546:
 case 547:
 case 549:
 case 550:
 case 551:
 case 552:
 case 554:
 case 555:
 case 558:
 case 559:
 case 560:
 case 561:
 case 562:
 case 564:
 case 565:
 case 566:
 case 567:
 case 568:
 case 571:
 case 572:
 case 574:
 case 575:
 case 576:
 case 578:
 case 579:
 case 580:
 case 582:
 case 583:
 case 587:
 case 588:
 case 589:
 case 594:
 case 596:
 case 597:
 case 598:
 case 599:
 case 600:
 case 601:
 case 602:
 case 603:
 case 604:
 case 605:
 case 609:
 return 1;default:return 0;}
}
extern void fn_00179040__guest(R5900Ctx*);
HLE(00179040)
{
 uint32_t v=c->r[4].w[0],gp=c->r[28].w[0];float opacity=1.0f;
 if(valid(v,1200)&&gb(v+1196)==1 && (gb(v+54)>>3)!=0 &&
    enclosed_car(gh(v+34)) && !gb(gp+3980)){
    int protected=0;
    for(unsigned i=0;i<9;++i){uint32_t ped=gw(v+1128+4*i);
        if(ped && (ped==gw(0x70a260)||ped==gw(0x70a260+444)))protected=1;
    }
    uint32_t vm=gw(v+20),cm=gw(0x6ff190+20);
    uint32_t vp=vm?vm+48:v+4,cp=cm?cm+48:0x6ff194;
    if(!protected&&valid(vp,12)&&valid(cp,12)){
        float d2=0;for(int k=0;k<3;++k){float d=u2f(gw(vp+4*k))-u2f(gw(cp+4*k));d2+=d*d;}
        float lod=u2f(gw(0x6ff280)); /* PAL TheCamera LOD distance multiplier */
        float detail=sqrtf(fmaxf(0,u2f(gw(gp+2572))));
        float range=fminf(25.0f*lod,fmaxf(12.0f,detail*0.70f));
        if(range>=12.0f && range<100.0f){float inner=range-8.0f;
            opacity=fmaxf(0,fminf(1,(range*range-d2)/(range*range-inner*inner)));}
    }
 }
 if(opacity<=0)return;
 float previous=sa_occupant_opacity;sa_occupant_opacity=opacity;
 fn_00179040__guest(c);sa_occupant_opacity=previous;
}

/* Time the entire world update, including un-sampled AI/collision stalls. */
#include "hle_hitch.h"
extern void fn_00283900__guest(R5900Ctx*);
extern void sa_control_cost_log(void);
extern int hle_pz_on;
HLE(00283900){
 uint64_t start=hle_hitch_now_us();fn_00283900__guest(c);
 uint64_t elapsed=hle_hitch_now_us()-start;
 hle_hitch_us[HITCH_WORLD]+=elapsed;
 if(!hle_pz_on)return;
 static unsigned frames,reports;
 if(++frames%512==0)sa_control_cost_log();
 if(elapsed>=100000 && reports++<32)
   LOG("Slow world update: iteration %llu %llu us\n",(unsigned long long)hle_hitch_it_n,(unsigned long long)elapsed);
}
