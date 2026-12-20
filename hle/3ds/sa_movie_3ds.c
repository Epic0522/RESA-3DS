/* Joined R3MVD02 playback: bottom LCD, retained top logo, A advances chapter.
 * Hardware MVD decode and independent NDSP PCM, before guest audio startup. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hle.h"
#include "hle_audio_3ds.h"
#include "sa_boot_3ds.h"
#define NAL_CAP (1024*1024)
#define CHUNK 32768
#define BUFS 4
static uint8_t *loading_map;
static int map_tried;
const uint8_t *sa_loading_map_pixels(void){
 if(map_tried)return loading_map;
 map_tried=1;
 FILE*f=fopen("sdmc:/3ds/resa/movies/loading-map.rgba","rb");
 if(!f){LOG("Loading map missing\n");return NULL;}
 loading_map=malloc(320*240*4);
 if(!loading_map||fread(loading_map,1,320*240*4,f)!=320*240*4){free(loading_map);loading_map=NULL;}
 fclose(f);return loading_map;
}
void sa_boot_assets_close(void){free(loading_map);loading_map=NULL;}
typedef struct {FILE *f;uint8_t *pcm;ndspWaveBuf waves[BUFS];int ready;} MovieAudio;
static void audio_fill(MovieAudio*a,int i){
 ndspWaveBuf*w=&a->waves[i];size_t n=fread(a->pcm+i*CHUNK,1,CHUNK,a->f)&~1u;
 if(!n)return;
 w->data_vaddr=a->pcm+i*CHUNK;w->nsamples=n/2;DSP_FlushDataCache(w->data_vaddr,n);ndspChnWaveBufAdd(1,w);
}
static void audio_prepare(MovieAudio*a,const char*path){
 memset(a,0,sizeof *a);
 if(!hle_3ds_audio_init())return;
 a->f=fopen(path,"rb");if(!a->f)return;
 a->pcm=linearAlloc(CHUNK*BUFS);if(!a->pcm)return;
 ndspChnReset(1);ndspChnSetFormat(1,NDSP_FORMAT_MONO_PCM16);ndspChnSetRate(1,32000);ndspChnSetInterp(1,NDSP_INTERP_LINEAR);
 float mix[12]={1,1};ndspChnSetMix(1,mix);a->ready=1;
 /* Queue while paused; first decoded picture starts audio. */
 ndspChnSetPaused(1,true);
 for(int i=0;i<BUFS;i++)audio_fill(a,i);
}
static void audio_pump(MovieAudio*a){
 if(!a->ready)return;
 for(int i=0;i<BUFS;i++)if(a->waves[i].status==NDSP_WBUF_DONE)audio_fill(a,i);
}
static void audio_close(MovieAudio*a){
 if(a->ready){ndspChnWaveBufClear(1);ndspChnReset(1);svcSleepThread(30000000);}
 if(a->pcm)linearFree(a->pcm);if(a->f)fclose(a->f);
}
static int skip_pressed(void){
 hidScanInput();return (hidKeysDown()&KEY_A)!=0;
}
static int audio_seek(MovieAudio*a,u32 sample){
 if(!a->ready)return 1;
 ndspChnSetPaused(1,true);ndspChnWaveBufClear(1);
 /* Let DSP retire the old queue before reusing its PCM storage. */
 svcSleepThread(10000000);
 memset(a->waves,0,sizeof a->waves);
 if(fseek(a->f,(long)sample*2,SEEK_SET))return 0;
 for(int i=0;i<BUFS;i++)audio_fill(a,i);
 return 1;
}
static void bottom_format(int movie){
 gfxSetScreenFormat(GFX_BOTTOM,movie?GSP_RGB565_OES:GSP_BGR8_OES);
 for(int i=0;i<2;i++){
  uint8_t*fb=gfxGetFramebuffer(GFX_BOTTOM,GFX_LEFT,NULL,NULL);unsigned n=320*240*(movie?2:3);
  memset(fb,0,n);GSPGPU_FlushDataCache(fb,n);gfxScreenSwapBuffers(GFX_BOTTOM,false);
  /* GSP has one pending swap per LCD: let each clear actually reach it. */
  gspWaitForVBlank();
 }
 gspWaitForVBlank();
}
static int read_exact(FILE*f,void*p,size_t n){return fread(p,1,n,f)==n;}
static void present_picture(const uint8_t*picture){
 GSPGPU_InvalidateDataCache(picture,320*240*2);
 uint8_t*fb=gfxGetFramebuffer(GFX_BOTTOM,GFX_LEFT,NULL,NULL);
 memcpy(fb,picture,320*240*2);GSPGPU_FlushDataCache(fb,320*240*2);
 gfxScreenSwapBuffers(GFX_BOTTOM,false);gspWaitForVBlank();
}
static int movie(const char*name){
 char path[256];snprintf(path,sizeof path,"sdmc:/3ds/resa/movies/%s.3mv",name);
 FILE*f=fopen(path,"rb");if(!f){LOG("Startup OP missing: %s\n",path);return 0;}
 struct {char magic[8];u16 w,h;u32 num,den,total,chapter,offset,sample;} head;
 if(!read_exact(f,&head,sizeof head)||memcmp(head.magic,"R3MVD02",8)||head.w!=240||head.h!=320||
    head.num!=24||head.den!=1||!head.chapter||head.chapter>=head.total||head.offset<sizeof head||
    head.sample!=(u64)head.chapter*32000/24){fclose(f);return 0;}
 uint8_t*nal=linearMemAlign(NAL_CAP,64);
 uint8_t*picture=linearMemAlign(320*240*2,64);
 if(!nal||!picture){if(nal)linearFree(nal);if(picture)linearFree(picture);fclose(f);return 0;}
 memset(picture,0,320*240*2);GSPGPU_FlushDataCache(picture,320*240*2);
 Result rc=mvdstdInit(MVDMODE_VIDEOPROCESSING,MVD_INPUT_H264,MVD_OUTPUT_BGR565,MVD_DEFAULT_WORKBUF_SIZE,NULL);
 if(rc){LOG("Startup OP MVD init failed: %08lx\n",(unsigned long)rc);linearFree(picture);linearFree(nal);fclose(f);return 0;}
 MovieAudio audio;snprintf(path,sizeof path,"sdmc:/3ds/resa/movies/%s.pcm",name);audio_prepare(&audio,path);
 MVDSTD_Config cfg;
 mvdstdGenerateDefaultConfig(&cfg,head.w,head.h,head.w,head.h,NULL,(u32*)picture,(u32*)picture);
 u32 frames=0,base_frame=0;u64 start=0;int skipped=0,clock_started=0,jump=0;
 /* Consume startup edge; holding A never advances both chapters. */
 hidScanInput();
 while(sa_system_mainloop()){
  ++hle_progress;
  if(jump||skip_pressed()){
   if(frames>=head.chapter){skipped=1;break;}
   /* The chapter begins with SPS/PPS + an IDR in the SAME encoded sequence.
    * Seek without exiting/reinitializing MVD or changing LCD format. */
   if(fseek(f,head.offset,SEEK_SET)||!audio_seek(&audio,head.sample))break;
   frames=base_frame=head.chapter;clock_started=0;jump=0;
  }
  u32 n;if(!read_exact(f,&n,4)||!n)break;
  if(n>NAL_CAP||!read_exact(f,nal,n)){LOG("Startup OP corrupt NAL\n");break;}
  GSPGPU_FlushDataCache(nal,n);MVDSTD_ProcessNALUnitOut out;memset(&out,0,sizeof out);
  rc=mvdstdProcessVideoFrame(nal,n,0,&out);
  if(!MVD_CHECKNALUPROC_SUCCESS(rc)){LOG("Startup OP decode failed: %08lx\n",(unsigned long)rc);break;}
  audio_pump(&audio);
  /* A successful SEI/AUD/parameter NAL is not a decoded picture. The
   * service can return OK for those units; publishing then shows its neutral
   * reference surface (grey), especially before film two's black title. */
  unsigned header=0;while(header<n && nal[header]==0)++header;
  if(header<n && nal[header]==1)++header;
  unsigned type=header<n ? nal[header]&31u : 0;
  if((type!=1 && type!=5) || rc==MVD_STATUS_PARAMSET || rc==MVD_STATUS_INCOMPLETEPROCESSING)continue;
  if(!clock_started){start=osGetTime();clock_started=1;if(audio.ready)ndspChnSetPaused(1,false);}
  u64 due=start+(u64)(frames-base_frame)*1000*head.den/head.num;
  while(osGetTime()<due&&sa_system_mainloop()){
   audio_pump(&audio);++hle_progress;
   if(skip_pressed()){jump=1;break;}gspWaitForVBlank();
  }
  if(jump)continue;
  cfg.physaddr_outdata0=osConvertVirtToPhys(picture);cfg.physaddr_outdata1=cfg.physaddr_outdata0;
  rc=mvdstdRenderVideoFrame(&cfg,true);
  if(rc!=MVD_STATUS_OK){LOG("Startup OP render failed: %08lx\n",(unsigned long)rc);break;}
  /* MVD never writes an LCD buffer. Publish only a complete decoded picture,
   * after discarding stale CPU cache lines left by hardware DMA. */
  present_picture(picture);++frames;
  if(frames>=head.total)break;
 }
 audio_close(&audio);mvdstdExit();linearFree(picture);linearFree(nal);fclose(f);
 LOG("Startup OP %s: %lu frames, skipped=%d\n",name,(unsigned long)frames,skipped);
 if(!sa_system_mainloop())hle_plat_exit(0);
 return frames!=0;
}
void sa_play_startup_movies(void){
 bool registered=false;
 if(R_FAILED(srvIsServiceRegistered(&registered,"mvd:STD"))||!registered){LOG("Startup OP: MVD service unavailable; continuing native boot\n");return;}
 /* One MVD initialization and one565 interval across both OP chapters. */
 bottom_format(1);
 int audio=hle_3ds_audio_init();
 if(audio)ndspChnSetPaused(0,true);
 movie("STARTUP");bottom_format(0);
 if(audio)ndspChnSetPaused(0,false);
}
