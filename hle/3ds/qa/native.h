/* Run one synchronous command through the PAL interpreter, in its own
 * non-mission thread on the EE stack. Outputs go to that thread's locals.
 * Never modify MAIN.SCM, the observed thread, a mission local or a flag. */
typedef struct {float x,y,z;} QaPoint;
typedef struct {uint32_t bits;uint8_t kind;} QaArg;
#define QI(n) ((QaArg){(uint32_t)(n),1})
#define QO(n) ((QaArg){(n),3})
static QaArg qf(float f){QaArg a={0,6};memcpy(&a.bits,&f,4);return a;}
#define QXYZ(v) qf((v).x),qf((v).y),qf((v).z)
#define QOUT QO(0),QO(1),QO(2)
static uint32_t out[3];
static int qa_call(R5900Ctx *c,unsigned op,const QaArg *args,size_t n) {
    static int busy;
    static R5900Ctx saved;
    uint32_t sp=c->r[29].w[0];
    memset(out,0,sizeof out);
    if(qa.stop || busy)return 0;
    if(n>8 || sp<0x10000 || sp>HLE_RAM_SIZE || (sp&15)){
        qa_stop("bad EE stack or argument count");return 0;
    }
    busy=1;
    saved=*c;
    /* PAL CollectParameters uses this shared working array between calls. */
    uint32_t params[8];
    memcpy(params,gptr(0x6fec10,sizeof params),sizeof params);
    uint32_t frame=sp-512,s=frame+96,code=s+256,p=code+2;
    memset(gptr(s,320),0,320);
    sw_(s+16,code);sw_(s+20,code);
    sh_(code,op);
    for(size_t i=0;i<n;i++){
        sb_(p++,args[i].kind);
        if(args[i].kind==3){sh_(p,args[i].bits);p+=2;}
        else{sw_(p,args[i].bits);p+=4;}
    }
    c->r[4].d[0]=s;
    c->r[29].w[0]=frame;
    fn_001fa8d0__guest(c);
    int ok=gw(s+20)==p && c->r[2].w[0]==0;
    int cond=gb(s+197)!=0;
    memcpy(out,gptr(s+60,sizeof out),sizeof out);
    memcpy(gptr(0x6fec10,sizeof params),params,sizeof params);
    *c=saved;
    busy=0;
    if(!ok){qa_event("unexpected opcode return",op,gw(s+20)-code);qa_stop("interpreter");return 0;}
    return cond;
}
#define QC(op,...) qa_call(c,op,(QaArg[]){__VA_ARGS__},sizeof((QaArg[]){__VA_ARGS__})/sizeof(QaArg))
static QaPoint qa_point(void){QaPoint p;memcpy(&p,out,sizeof p);return p;}
static int live_car(R5900Ctx*c,unsigned car){
    return QC(0x056e,QI(car)) && !QC(0x0119,QI(car)) && !qa.stop;
}
static int seated(R5900Ctx*c,unsigned ped,unsigned car){
    return QC(0x056d,QI(ped)) && !QC(0x0118,QI(ped)) && QC(0x0448,QI(ped),QI(car));
}
static int driver(R5900Ctx*c,unsigned car){
    if(!live_car(c,car)||!seated(c,G(28),car))return 0;
    QC(0x046c,QI(car),QO(0));
    return !qa.stop && out[0]==G(28);
}
static void board(R5900Ctx*c,unsigned vehicle,unsigned bit) {
    if((qa.boarded&bit)||!live_car(c,vehicle)||!QC(0x044b,QI(G(28))))return;
    QC(0x036a,QI(G(28)),QI(vehicle));
    qa.boarded|=bit;
    qa_event("board request",bit,vehicle);
}
static void move_car(R5900Ctx*c,unsigned car,QaPoint p){
    QC(0x04ba,QI(car),qf(0));
    QC(0x00ab,QI(car),QXYZ(p));
}
static void travel(R5900Ctx*c,int id,unsigned car,QaPoint p,unsigned a,unsigned b){
    if(qa.sent&(1u<<id))return;
    if(!(p.x>=-3000 && p.x<=3000 && p.y>=-3000 && p.y<=3000 && p.z>=0 && p.z<500)){
        qa_stop("invalid travel coordinates");return;
    }
    if(!driver(c,car) || (a&&!seated(c,a,car)) || (b&&!seated(c,b,car)))return;
    QC(0x04e4,qf(p.x),qf(p.y));
    QC(0x03cb,QXYZ(p));
    if(!driver(c,car) || (a&&!seated(c,a,car)) || (b&&!seated(c,b,car)))return;
    move_car(c,car,p);
    if(qa.stop)return;
    qa.sent|=1u<<id;
    qa_event("driver/passengers checked; moved vehicle",id,car);
}
