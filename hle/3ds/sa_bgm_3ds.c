/* NDSP0: native game mix; NDSP1: startup movies/frontend; NDSP2: finale.
 * Only this worker opens/decodes files and owns NDSP2 and its wave buffers. */
#include "sa_bgm_3ds.h"
#include "sa_music_config.h"
#include "sa_bgm_wave.h"
#include "sa_worker_core.h"
#include "sa_finale_duck.h"
#include <math.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#define BGM_CHANNEL 2
#define BGM_RATE 24000
#define NBUF 8
#define FRAMES 2048
static Thread worker;
static LightLock lock=1;
static LightEvent parked;
static int quitting,suspended,manual_pause;
static int enabled=SA_HAS_FINALE_MUSIC;
static int setting_loaded,menu_installed;
static int probe_config_byte=-2,probe_config_errno,probe_toggle_count;
/* Opt-in diagnosis. No gameplay file writes: export only on entering pause. */
static int probe_on,probe_init,probe_core=-99,probe_open,probe_errno,probe_playing,probe_held;
static unsigned probe_posts,probe_reads,probe_last_op,probe_last_track;
static uint64_t probe_samples;
static unsigned probe_script[3],probe_base[3],probe_ip[3],probe_calls[3];
static const unsigned probe_points[3][3]={{6322,26704,27454},{67,2203,14294},{2736,39391,0}};
static int32_t probe_distance[3][3];
static void probe_script_seen(unsigned which,uint32_t script,uint32_t base,uint32_t ip,unsigned prefix){
 if(!probe_on)return;
 probe_script[which]=script;probe_base[which]=base;probe_ip[which]=ip;++probe_calls[which];
 for(unsigned k=0;k<3;k++)if(probe_points[which][k]){
  int32_t d=(int32_t)(ip-base-prefix-probe_points[which][k]);
  if(llabs((long long)d)<llabs((long long)probe_distance[which][k]))probe_distance[which][k]=d;
 }
}

static struct {int op,track,loop;} commands[32];
static unsigned head,tail;
static float native_gain=0.63095734f;
static ndspWaveBuf buffers[NBUF];
static int16_t*memory;
/* Main-thread mission state. 0=unowned,1=Hold,2=top conversation,
 * 3=Smoke fight,4=post-Smoke hold,5=escape,6=stopped,7=Young. */
static int phase,title_track,was_car;
static SaFinaleDuck chase_duck;
static uint64_t title_until;
static const char*paths[2][2]={{"sdmc:/3ds/resa/disc/AUDIO/MUSIC/HOLD_FM.WAV","sdmc:/3ds/resa/disc/AUDIO/MUSIC/HOLD_LOOP.WAV"},{"sdmc:/3ds/resa/disc/AUDIO/MUSIC/YOUNG_FM.WAV","sdmc:/3ds/resa/disc/AUDIO/MUSIC/YOUNG_LOOP.WAV"}};
static void probe_dump(void){
 if(!probe_on)return;
 extern void sa_cutscene_probe_dump(FILE*);
 extern void audio_host_3ds_probe_dump(FILE*);
 extern void hle_hitch_probe_dump(FILE*) __attribute__((weak));
 extern void hle_raster_pressure_dump(FILE*) __attribute__((weak));
 extern void hle_copy_pressure_dump(FILE*) __attribute__((weak));
 extern void hle_gpu_pressure_dump(FILE*) __attribute__((weak));
 extern void hle_3ds_audio_transport_dump(FILE*) __attribute__((weak));
 FILE*f=fopen("sdmc:/3ds/resa/audio_finale_probe.txt","w");if(!f)return;
 fprintf(f,"SA audio/finale diagnostic 20261102-opt17; saved on pause\n");
 LightLock_Lock(&lock);
 fprintf(f,"init=%d worker=%d core=%d enabled=%d phase=%d title=%d manual_pause=%d suspended=%d gain=%g\n",probe_init,worker!=NULL,probe_core,enabled,phase,title_track,manual_pause,suspended,(double)native_gain);
 fprintf(f,"channel=%d configured_rate=%d setting_loaded=%d config_byte=%d config_errno=%d toggles=%d\n",BGM_CHANNEL,BGM_RATE,setting_loaded,probe_config_byte,probe_config_errno,probe_toggle_count);
 fprintf(f,"posts=%u reads=%u last_op=%u last_track=%u open=%d errno=%d playing=%d held=%d samples=%llu\n",probe_posts,probe_reads,probe_last_op,probe_last_track,probe_open,probe_errno,probe_playing,probe_held,(unsigned long long)probe_samples);
 LightLock_Unlock(&lock);
 for(unsigned i=0;i<3;i++)fprintf(f,"FINALE%c calls=%u script=%08x base=%08x ip=%08x closest=%d,%d,%d\n",'A'+i,probe_calls[i],probe_script[i],probe_base[i],probe_ip[i],(int)probe_distance[i][0],(int)probe_distance[i][1],(int)probe_distance[i][2]);
 sa_cutscene_probe_dump(f);audio_host_3ds_probe_dump(f);
 if(hle_raster_pressure_dump)hle_raster_pressure_dump(f);
 if(hle_copy_pressure_dump)hle_copy_pressure_dump(f);
 if(hle_gpu_pressure_dump)hle_gpu_pressure_dump(f);
 if(hle_hitch_probe_dump)hle_hitch_probe_dump(f);
 if(hle_3ds_audio_transport_dump)hle_3ds_audio_transport_dump(f);
 fclose(f);
}
enum{START=1,FADE_HOLD,FADE_STOP,RESUME,STOP};
static void post(int op,int track,int loop){if(!worker)return;LightLock_Lock(&lock);unsigned next=(head+1)%32;if(next!=tail){commands[head].op=op;commands[head].track=track;commands[head].loop=loop;head=next;if(probe_on){++probe_posts;probe_last_op=op;probe_last_track=track;}}LightLock_Unlock(&lock);}
static void close_wave(SaBgmWave*w){if(w->f)fclose(w->f);w->f=NULL;}
static void bgm_worker(void*unused){
 (void)unused;SaBgmWave w={0};int track=0,part=0,playing=0,held=0,fading=0,next=0;float fade=1;uint64_t last=osGetTime();long reopen_at=0;int file_parked=0;
 ndspChnReset(BGM_CHANNEL);ndspChnSetFormat(BGM_CHANNEL,NDSP_FORMAT_MONO_PCM16);ndspChnSetRate(BGM_CHANNEL,BGM_RATE);ndspChnSetInterp(BGM_CHANNEL,NDSP_INTERP_POLYPHASE);
 for(;;){
  LightLock_Lock(&lock);int quit=quitting,sleep=suspended,pause=manual_pause||!enabled;float gain=native_gain;
  if(sleep){ndspChnSetPaused(BGM_CHANNEL,true);if(w.f){reopen_at=ftell(w.f);close_wave(&w);file_parked=1;}LightEvent_Signal(&parked);}
  LightLock_Unlock(&lock);if(quit)break;
  uint64_t now=osGetTime(),delta=now-last;last=now;
  if(sleep){svcSleepThread(4000000);continue;}
  if(file_parked){w.f=fopen(paths[track-1][part],"rb");if(!w.f||fseek(w.f,reopen_at,SEEK_SET)){close_wave(&w);playing=0;}file_parked=0;}
  for(;;){LightLock_Lock(&lock);if(tail==head){LightLock_Unlock(&lock);break;}int op=commands[tail].op,t=commands[tail].track,l=commands[tail].loop;tail=(tail+1)%32;if(probe_on)++probe_reads;LightLock_Unlock(&lock);
   if(op==START){ndspChnWaveBufClear(BGM_CHANNEL);close_wave(&w);memset(buffers,0,sizeof buffers);next=0;track=t;part=l;held=fading=0;fade=1;errno=0;playing=bgm_wave_open(&w,paths[track-1][part]);if(probe_on){LightLock_Lock(&lock);probe_open=playing?1:-1;probe_errno=errno;LightLock_Unlock(&lock);}}
   else if(op==FADE_HOLD||op==FADE_STOP){if(playing){fading=op;fade=1;}}
   else if(op==RESUME){held=fading=0;fade=1;}
   else if(op==STOP){playing=held=fading=0;ndspChnWaveBufClear(BGM_CHANNEL);close_wave(&w);}
  }
  if(!pause&&playing&&!held&&fading){fade-=delta/1500.f;if(fade<=0){fade=0;if(fading==FADE_HOLD)held=1;else{playing=0;ndspChnWaveBufClear(BGM_CHANNEL);close_wave(&w);}fading=0;}}
  float mix[12]={gain*fade,gain*fade};ndspChnSetMix(BGM_CHANNEL,mix);ndspChnSetPaused(BGM_CHANNEL,pause||held||!playing);
  if(playing&&!held&&!pause){for(unsigned k=0;k<NBUF;k++){
   ndspWaveBuf*b=&buffers[next];if(b->status==NDSP_WBUF_PLAYING||b->status==NDSP_WBUF_QUEUED)break;
   int16_t*dst=memory+next*FRAMES;unsigned n=bgm_wave_read(&w,dst,FRAMES);
   if(n<FRAMES){/* FM EOF and every loop EOF continue inside the same block. */
    if(w.read!=w.total){playing=0;break;}
    close_wave(&w);part=1;if(!bgm_wave_open(&w,paths[track-1][part])){playing=0;break;}
    unsigned more=bgm_wave_read(&w,dst+n,FRAMES-n);n+=more;
   }
   if(!n){playing=0;break;}b->data_vaddr=dst;b->nsamples=n;DSP_FlushDataCache(dst,n*2);ndspChnWaveBufAdd(BGM_CHANNEL,b);if(probe_on){LightLock_Lock(&lock);probe_samples+=n;LightLock_Unlock(&lock);}next=(next+1)%NBUF;
  }}
  if(probe_on){LightLock_Lock(&lock);probe_playing=playing;probe_held=held;LightLock_Unlock(&lock);}
  svcSleepThread(4000000);
 }
 ndspChnWaveBufClear(BGM_CHANNEL);ndspChnReset(BGM_CHANNEL);close_wave(&w);
}
static void load_setting(void){
 if(!setting_loaded){setting_loaded=1;errno=0;FILE*f=fopen("sdmc:/3ds/resa/finale_bgm.cfg","rb");probe_config_errno=errno;probe_config_byte=-1;if(f){int b=fgetc(f);probe_config_byte=b;if(b=='0'||b=='1'){LightLock_Lock(&lock);enabled=b=='1';LightLock_Unlock(&lock);}fclose(f);}}
}
void sa_bgm_init(void){
 if(!SA_HAS_FINALE_MUSIC)return;
 if(worker)return;load_setting();
 if(!probe_init){/* Release: audio reporting stays OFF even if an old marker remains. */probe_on=0;for(unsigned i=0;i<3;i++)for(unsigned j=0;j<3;j++)probe_distance[i][j]=INT_MAX;}probe_init=1;LightEvent_Init(&parked,RESET_STICKY);memory=linearAlloc(NBUF*FRAMES*2);if(!memory){probe_init=-1;return;}int core;worker=sa_worker_create(bgm_worker,NULL,32768,0x2e,&core);probe_core=core;probe_init=worker?2:-2;if(!worker){linearFree(memory);memory=NULL;}}
void sa_bgm_shutdown(void){if(!worker)return;LightLock_Lock(&lock);quitting=1;LightLock_Unlock(&lock);threadJoin(worker,U64_MAX);threadFree(worker);worker=NULL;linearFree(memory);memory=NULL;}
void sa_bgm_suspend(int value){if(!worker)return;LightLock_Lock(&lock);if(value)LightEvent_Clear(&parked);suspended=value;LightLock_Unlock(&lock);if(value)LightEvent_Wait(&parked);}
void sa_bgm_pause(int value){int dump=value&&!manual_pause;LightLock_Lock(&lock);manual_pause=value;LightLock_Unlock(&lock);if(dump)probe_dump();}
void sa_bgm_gain(float db){if(!worker)return;db=sa_finale_duck_gain(&chase_duck,db);float g=powf(10.f,db/20.f);
 /* Native Audio music preference is0..64 (PAL action15, menu+89). */
 unsigned volume=gb(0x7005a0+89);if(volume>64)volume=64;g*=volume/64.f;if(!isfinite(g)||g>1)g=1;if(g<0)g=0;LightLock_Lock(&lock);native_gain=g;LightLock_Unlock(&lock);}
int sa_bgm_locked(void){return worker&&enabled&&phase>=1&&phase!=6;}
static void start(int t,int loop){post(START,t,loop);}
static void show(int t){title_track=t;title_until=osGetTime()+2500;}
void sa_bgm_reset(void){phase=title_track=was_car=0;sa_finale_duck_reset(&chase_duck);post(STOP,0,0);}
void sa_bgm_command(R5900Ctx*c,uint32_t script){
 if(!SA_HAS_FINALE_MUSIC)return;
 
 if((gb(script+8)|32)!='f')return;
 unsigned char name[8];for(int i=0;i<8;i++)name[i]=gb(script+8+i)|32;
 int a=!memcmp(name,"finalea",7),b=!memcmp(name,"finaleb",7),f=!memcmp(name,"finalec",7);if(!a&&!b&&!f)return;
 /* PAL mission table entries110/111/112 point before SCRIPT_NAME.
  * FINALEA has a45-byte prologue; B/C have43. Never share that offset. */
 uint32_t prefix=a?45:43;
 uint32_t ip=gw(script+20),off=ip-gw(script+16);probe_script_seen(a?0:b?1:2,script,gw(script+16),ip,prefix);if(off<prefix)return;off-=prefix;
 if(a&&(off==0||off==11)){phase=0;title_track=was_car=0;sa_finale_duck_reset(&chase_duck);post(STOP,0,0);}
 /* Every offset is an instruction boundary in the hash-verified owner PAL SCM.
  * The game executes only the successful wall predicate's fall-through6322. */
 if(a&&off==6322&&phase==0){phase=1;start(1,0);show(1);}
 if(a&&off==26704&&phase==1){phase=2;post(FADE_STOP,0,0);}
 if(a&&off==27454&&phase==2){phase=3;start(1,1);}
 if(b&&off==67&&phase==3){phase=4;post(FADE_HOLD,0,0);}
 if(b&&off==2203&&phase==4){phase=5;post(RESUME,0,0);}
 if(b&&off==14294&&phase==5){phase=6;title_track=0;post(FADE_STOP,0,0);}
 if(f&&off==2736&&phase!=7){phase=7;was_car=1;sa_finale_duck_reset(&chase_duck);start(2,0);show(2);}
 if(f&&phase==7)sa_finale_duck_event(&chase_duck,off);
 if(f&&off==39391&&phase==7){phase=6;title_track=0;sa_finale_duck_reset(&chase_duck);post(FADE_STOP,0,0);}
 unsigned op=gb(ip)|(gb(ip+1)<<8);if(op==0xba&&gb(ip+2)==9&&!memcmp(gptr(ip+3,6),"M_FAIL",6)){phase=0;title_track=0;sa_finale_duck_reset(&chase_duck);post(STOP,0,0);}
 (void)c;
}
/* Native radio title typography, top-screen position, colour and outline.
 * Save native font globals and guest stack so this cannot leak into subtitles. */
extern void fn_002a8bf0(R5900Ctx*),fn_002a8e40(R5900Ctx*),fn_002a8de0(R5900Ctx*),fn_002a8a00(R5900Ctx*),fn_002a8dd0(R5900Ctx*),fn_002a8e50(R5900Ctx*),fn_002a8c80(R5900Ctx*),fn_002a8db0(R5900Ctx*),fn_002a8ca0(R5900Ctx*),fn_002a8b00(R5900Ctx*),fn_002a7020(R5900Ctx*),fn_002a8820(R5900Ctx*),fn_00263f30(R5900Ctx*);
void sa_bgm_draw(R5900Ctx*c){
 if(!sa_bgm_locked())return;R5900Ctx saved=*c;c->r[4].d[0]=(uint64_t)-1;c->r[5].d[0]=0;fn_00263f30(c);int car=c->r[2].w[0]!=0;*c=saved;
 if(phase==7){if(car&&!was_car)show(2);was_car=car;}
 extern int sa_pad_menu_active(void);
 if(!title_track||osGetTime()>=title_until||sa_pad_menu_active()||gb(0x700000-3635))return;
 uint32_t sp=c->r[29].w[0];if(sp<0x100200||sp>=hle_ram_end)return;
 unsigned char stack[128],font[128];memcpy(stack,gptr(sp-128,128),128);memcpy(font,gptr(0x7c0000+12192,128),128);
 c->r[29].w[0]=sp-256;uint32_t text=sp-112,colour=sp-32;
 strcpy(gptr(text,64),title_track==1?"'Hold the Line'":"'Young Turks'");
 fn_002a8820(c);
 c->r[4].w[0]=2;fn_002a8bf0(c);c->r[4].w[0]=0;fn_002a8e40(c);c->r[4].w[0]=c->r[5].w[0]=0;fn_002a8de0(c);
 c->fpr[12].f=.6f;c->fpr[13].f=.9f;fn_002a8a00(c);c->r[4].w[0]=1;fn_002a8dd0(c);c->r[4].w[0]=0;fn_002a8e50(c);c->fpr[12].f=0;fn_002a8c80(c);c->r[4].w[0]=1;fn_002a8db0(c);
 uint8_t rgba[4]={0,0,0,255};memcpy(gptr(colour,4),rgba,4);c->r[4].w[0]=colour;fn_002a8ca0(c);rgba[0]=144;rgba[1]=173;rgba[2]=199;memcpy(gptr(colour,4),rgba,4);c->r[4].w[0]=colour;fn_002a8b00(c);
 c->r[4].w[0]=text;c->fpr[12].f=320;c->fpr[13].f=22;fn_002a7020(c);fn_002a8820(c);
 memcpy(gptr(0x7c0000+12192,128),font,128);memcpy(gptr(sp-128,128),stack,128);*c=saved;
}

/* Native Audio page3: append one selectable ON/OFF row, retaining native
 * cursor, arrows, confirm sound, spacing and the original six options. */
void sa_bgm_menu_init(void){
 if(!SA_HAS_FINALE_MUSIC)return;
 
 load_setting();
 if(!menu_installed&&!memcmp(gptr(0x602069,7),"FEA_OUT",7)){
  uint8_t row[18];memcpy(row,gptr(0x6020c2,18),18);row[0]=17;memset(row+1,0,8);memcpy(row+1,"FMBGM",5);memcpy(gptr(0x6020d4,18),row,18);
  /* Row7 remains a zero-action terminator. Its unused text bytes hold the
   * additional native byte string; no original resource or GXT is modified. */
  memcpy(gptr(0x6020e7,17),"Final mission BGM",17);menu_installed=1;
 }
}
int sa_bgm_enabled(void){return enabled;}
extern void fn_0023b400__guest(R5900Ctx*),fn_0018ed90__guest(R5900Ctx*);
HLE(0023b400){uint32_t m=c->r[4].w[0];if(SA_HAS_FINALE_MUSIC&&gb(m+369)==3&&gw(m+96)==6){
 LightLock_Lock(&lock);enabled=!enabled;++probe_toggle_count;LightLock_Unlock(&lock);
 if(phase==2||phase==6)post(STOP,0,0);
 FILE*f=fopen("sdmc:/3ds/resa/finale_bgm.cfg.tmp","wb");if(f){int ok=fputc(enabled?'1':'0',f)!=EOF;ok=fclose(f)==0&&ok;if(ok)rename("sdmc:/3ds/resa/finale_bgm.cfg.tmp","sdmc:/3ds/resa/finale_bgm.cfg");}
 }else fn_0023b400__guest(c);}
HLE(0018ed90){if(SA_HAS_FINALE_MUSIC&&c->r[5].w[0]==0x6020d5)c->r[2].d[0]=0x6020e7;else fn_0018ed90__guest(c);}
