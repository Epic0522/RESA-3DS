/* Runs before guest ELF/disc initialization. Original assets, own UI/input. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sa_frontend.h"
#include "hle_audio_3ds.h"
int sa_frontend_run(void){
 SaMenuAssets assets;SaMenuState state={0};
 const char*base="sdmc:/3ds/resa/";
 (void)base;
 if(!sa_menu_assets(&assets,"sdmc:/3ds/resa/frontend/MENU.BIN")){
  fprintf(stderr,"Standalone frontend: missing/invalid frontend/MENU.BIN\n");return -1;
 }
 sa_menu_prefs_read("sdmc:/3ds/resa/frontend.cfg");
 sa_menu_scan(&state,"sdmc:/3ds/resa/saves");
 uint8_t *rgb=malloc(400*240*3);if(!rgb){free(assets.memory);return -1;}
 int audio=hle_3ds_audio_init();int16_t *samples[3]={0};ndspWaveBuf waves[3];memset(waves,0,sizeof waves);
 if(audio){
  ndspChnReset(1);ndspChnSetFormat(1,NDSP_FORMAT_STEREO_PCM16);ndspChnSetInterp(1,NDSP_INTERP_LINEAR);
  for(int i=0;i<3;i++){
   size_t n=assets.sounds[i].frames*4;samples[i]=linearAlloc(n);
   if(samples[i]){memcpy(samples[i],assets.sounds[i].pcm,n);DSP_FlushDataCache(samples[i],n);waves[i].data_vaddr=samples[i];waves[i].nsamples=assets.sounds[i].frames;}
  }
 }
 fprintf(stderr,"Standalone frontend: active before guest startup; %u saves\n",state.count);
 int running=1,dirty=1;unsigned held_old=0;uint64_t repeat=0;
 while(aptMainLoop()&&!state.start){
  hidScanInput();unsigned down=hidKeysDown(),held=hidKeysHeld();circlePosition cp;hidCircleRead(&cp);
  unsigned logical=0;if(held&KEY_DUP||cp.dy>48)logical|=SA_MENU_UP;
  if(held&KEY_DDOWN||cp.dy<-48)logical|=SA_MENU_DOWN;
  if(held&KEY_DLEFT||cp.dx<-48)logical|=SA_MENU_LEFT;
  if(held&KEY_DRIGHT||cp.dx>48)logical|=SA_MENU_RIGHT;
  uint64_t now=osGetTime();unsigned keys=logical&~held_old;
  if(keys)repeat=now+350;
  else if(logical&&now>=repeat){keys=logical;repeat=now+110;}
  held_old=logical;
  if(down&(KEY_B|KEY_A))keys|=SA_MENU_OK;
  if(down&KEY_X)keys|=SA_MENU_BACK;
  if((down&KEY_START)&&state.page==0){running=0;break;}
  int sound=sa_menu_input(&state,keys);
  if(sound>=0){
   dirty=1;
   if(audio&&samples[sound]){
    ndspChnWaveBufClear(1);ndspChnSetRate(1,assets.sounds[sound].rate);
    float mix[12]={sa_frontend_prefs.sfx/64.0f,sa_frontend_prefs.sfx/64.0f};ndspChnSetMix(1,mix);
    waves[sound].status=NDSP_WBUF_FREE;ndspChnWaveBufAdd(1,&waves[sound]);
   }
  }
  if(dirty){
   sa_menu_render(&assets,&state,rgb);
   for(int pass=0;pass<2;pass++){
    u16 w,h;uint8_t*fb=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,&w,&h);
    for(unsigned y=0;y<240;y++)for(unsigned x=0;x<400;x++){
     const uint8_t*p=rgb+(y*400+x)*3;uint8_t*d=fb+((x*240)+(239-y))*3;d[0]=p[2];d[1]=p[1];d[2]=p[0];
    }
    fb=gfxGetFramebuffer(GFX_BOTTOM,GFX_LEFT,&w,&h);memset(fb,0,320*240*3);
    gfxFlushBuffers();gfxSwapBuffers();gspWaitForVBlank();
   }dirty=0;
  }else gspWaitForVBlank();
 }
 if(audio){ndspChnReset(1);ndspChnWaveBufClear(1);svcSleepThread(30000000);}
 for(int i=0;i<3;i++)if(samples[i])linearFree(samples[i]);
 free(rgb);free(assets.memory);
 sa_menu_prefs_write("sdmc:/3ds/resa/frontend.cfg");
 if(!running||!state.start)return 0;
 fprintf(stderr,"Standalone frontend: confirmed %s; starting guest loading\n",sa_frontend_save[0]?sa_frontend_save:"new game");
 return 1;
}
