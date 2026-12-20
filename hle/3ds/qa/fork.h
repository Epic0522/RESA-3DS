/* RYDER2. Stage each original crate outside the truck. Once settled the
 * only inputs are right stick and forklift speed, never object attachment,
 * crate movement, mission counters, or the developer completion branch. */
static void accept_leg(unsigned id);
static QaPoint offset_car(R5900Ctx*c,unsigned car,float y){
    QC(0x0407,QI(car),qf(0),qf(y),qf(0),QOUT);
    return qa_point();
}
static float distance2(QaPoint a,QaPoint b){
    float x=a.x-b.x,y=a.y-b.y;return x*x+y*y;
}
static void fork_step(unsigned phase){
    qa.fork=phase;qa.phase_start=hle_mainloop_iters;
}
static void fork_tick(R5900Ctx*c){
    unsigned truck=L(95),fork=L(99);
    if(qa.loads>=6 || L(271)!=0)return;
    if(L(127)!=qa.loads || L(200)!=6){qa_stop("unexpected cargo count");return;}
    if(!driver(c,fork) || !live_car(c,truck)){
        if(qa.fork)qa_stop("lost forklift or truck");
        return;
    }
    unsigned elapsed=hle_mainloop_iters-qa.phase_start;
    if(!qa.fork){
        if(!L(267))return; /* wait for the mission to park and freeze the truck */
        for(qa.box=4;qa.box<24;qa.box++){
            unsigned obj=L(62+qa.box);
            if(!(qa.seen_boxes&(1u<<qa.box)) && QC(0x03ca,QI(obj)) &&
               !QC(0x0366,QI(obj)) && !QC(0x0685,QI(obj)))break;
        }
        if(qa.box==24){qa_stop("no intact cargo");return;}
        qa.box_handle=L(62+qa.box);
        qa_event("stage original crate",qa.box,qa.box_handle);
        fork_step(1);elapsed=0;
    }
    unsigned obj=qa.box_handle;
    if(!QC(0x03ca,QI(obj)) || L(62+qa.box)!=obj || QC(0x0366,QI(obj))){
        qa_stop("cargo lost or damaged");return;
    }
    if(qa.fork==1){
        QaPoint start=offset_car(c,truck,-8.7f);
        start.z=12.68f;
        QC(0x0174,QI(truck),QO(0));float heading=qa_point().x;
        if(!isfinite(heading)||!(start.x>2740&&start.x<2810&&start.y< -2380&&start.y> -2450)){
            qa_stop("truck not at warehouse");return;
        }
        move_car(c,fork,start);
        QC(0x0175,QI(fork),qf(heading));
        qa.axis=(qa.attempt&1)?256:1;
        fork_step(2);
    }else if(qa.fork==2){
        if(elapsed<40)return;
        qa.axis=0;
        QaPoint floor=offset_car(c,fork,qa.attempt<2?2.18f:1.83f);
        floor.z=13.32f;
        float staging=distance2(floor,offset_car(c,truck,-2.61f));
        if(!(staging>7.0f && staging<40.0f)){
            qa_stop("staging too close to marker");return;
        }
        QC(0x0174,QI(fork),QO(0));float heading=qa_point().x;
        QC(0x0453,QI(obj),qf(0),qf(0),qf(heading));
        QC(0x01bc,QI(obj),QXYZ(floor));
        QC(0x0381,QI(obj),qf(0),qf(0),qf(0));
        fork_step(3);
    }else{
        QC(0x01bb,QI(obj),QOUT);QaPoint pos=qa_point();
        QaPoint tip=offset_car(c,fork,2.0f);
        QaPoint rear=offset_car(c,truck,-2.61f);
        if(qa.stop)return;
        if(qa.fork==3){
            if(elapsed<15)return;
            if(!(pos.z>12.8f && pos.z<14.2f && distance2(pos,rear)>6.0f)){
                qa_stop("crate failed to settle");return;
            }
            qa.initial_z=pos.z;qa.initial_tip_z=tip.z;qa.high=0;
            qa.axis=(qa.attempt&1)?1:256;
            fork_step(4);
        }else if(qa.fork==4){
            float dz=(pos.z-qa.initial_z)-(tip.z-qa.initial_tip_z);
            if(dz>0.55f && dz<4.0f && pos.z>qa.initial_z+0.5f && distance2(pos,tip)<0.65f)
                qa.high++;
            else qa.high=0;
            if(qa.high>=3){
                qa.axis=0;
                qa_event("real lift cm",qa.box,(unsigned)(dz*100));
                fork_step(5);
            }else if(elapsed>60){
                qa.axis=0;
                if(++qa.attempt==4){qa_stop("lift not observed");return;}
                qa_event("retry lift",qa.box,qa.attempt);
                fork_step(1);
            }
        }else if(qa.fork==5){
            float dist=distance2(pos,rear);
            if(elapsed>150 || !(dist<40 && distance2(pos,tip)<1.4f && pos.z>qa.initial_z+0.28f)){
                QC(0x04ba,QI(fork),qf(0));qa_stop("cargo did not travel with forks");return;
            }
            QC(0x04ba,QI(fork),qf(dist<0.55f?0:dist<2.25f?2.0f:5.5f));
        }
    }
}
static void ryder(R5900Ctx*c,unsigned at){
    if(at==4584)board(c,L(95),1);
    if(at==4798)travel(c,0,L(95),(QaPoint){2699.293f,-2395.013f,12.6172f},G(544),0);
    if(at==4912 && driver(c,L(95)) && seated(c,G(544),L(95)))accept_leg(0);
    if(qa.accepted==0)return;
    if((at==32510 || at==32699) && ((L(34)==3 && L(35)==1) || (at==32699 && L(34)==4)) && qa.gate_tries<10 &&
       (!qa.gate_tries || hle_mainloop_iters-qa.shot_at>12)){
        int second=at==32699;
        if(second!=(L(133)!=0))return;
        QC(0x01bb,QI(L(second?61:60)),QOUT);QaPoint p=qa_point();
        float dx=second?1.5f:-1.5f;
        QC(0x06bc,qf(p.x+dx),qf(p.y),qf(p.z),qf(p.x-dx),qf(p.y),qf(p.z),QI(60));
        qa.gate_tries++;qa.shot_at=hle_mainloop_iters;
        qa_event("switch shot",second,qa.gate_tries);
    }
    if(at==32522 || at==32787){
        qa.doors|=at==32522?1:2;qa_event("switch damage branch",qa.doors,0);
    }
    if(at==14441 || at==14836)board(c,L(99),2);
    if(at==16457 && L(34)==5)fork_tick(c);
    if(at==16663 && L(42)==qa.box && qa.fork==5 && L(62+qa.box)==qa.box_handle){
        if(!qa.gate)qa_event("original cargo and seated-driver checks",qa.box,qa.loads);
        qa.gate=1;
    }
    if(at==16715){
        if(!qa.gate||qa.fork!=5||L(272)!=qa.box||L(127)!=qa.loads){
            qa_stop("unmatched cargo trigger");return;
        }
        qa.gate=2;
    }
    if(at==16958){
        if(qa.gate!=2||L(272)!=qa.box||L(127)!=qa.loads+1){
            qa_stop("missing native increment");return;
        }
        qa.seen_boxes|=1u<<qa.box;qa.loads++;
        qa_event("native load count",qa.loads,qa.box);
        qa.gate=qa.attempt=qa.axis=0;fork_step(0);
    }
    if(at==17534){
        if(qa.loads!=6 || L(127)!=6 || L(271)!=0){qa_stop("quota mismatch");return;}
        qa.stage=1;qa_event("native quota accepted",qa.loads,0);
    }
    if(at==19305 && qa.stage)board(c,L(95),4);
    if(at==22378 && qa.stage && QC(0x056d,QI(G(544))) && !QC(0x0118,QI(G(544))))
        travel(c,1,L(95),(QaPoint){2454.6257f,-1972.5344f,12.5617f},0,0);
    if(at==22450)accept_leg(1);
}
