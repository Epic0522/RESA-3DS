#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "sa_startup_3ds.h"
#include "sa_install_check.h"
uint32_t sa_device_white;
static volatile int device_result;
static void material_probe(void*)
{
 const unsigned w=320,h=240,pixels=w*h,bytes=pixels*2;
 u8*input=(u8*)linearMemAlign(bytes,0x80);u16*output=(u16*)linearMemAlign(bytes,0x80);
 bool ok=false;
 if(input&&output){
  for(unsigned i=0;i<pixels;i+=2){u8 y=i<pixels/2?0:255;
   input[i*2]=input[i*2+2]=y;input[i*2+1]=input[i*2+3]=128;}
  memset(output,0x5a,bytes);
  if(R_SUCCEEDED(GSPGPU_FlushDataCache(input,bytes))&&R_SUCCEEDED(GSPGPU_FlushDataCache(output,bytes))&&
     mvdstdInit(MVDMODE_COLORFORMATCONV,MVD_INPUT_YUYV422,MVD_OUTPUT_BGR565,0,NULL)==0){
   MVDSTD_Config config;mvdstdGenerateDefaultConfig(&config,w,h,w,h,(u32*)input,(u32*)output,NULL);
   ok=mvdstdConvertImage(&config)==MVD_STATUS_OK;mvdstdExit();
   if(ok)ok=R_SUCCEEDED(GSPGPU_InvalidateDataCache(output,bytes));
   if(ok){unsigned black=0,white=0;u16 material=0;
    for(unsigned i=0;i<pixels;++i){if(output[i]==0)++black;if(output[i]==0xffff){++white;material=output[i];}}
    ok=black==pixels/2&&white==pixels/2;
    if(ok){u32 r=material&31,g=(material>>5)&63,b=(material>>11)&31;
     sa_device_white=0xff|(((b<<3)|(b>>2))<<8)|(((g<<2)|(g>>4))<<16)|(((r<<3)|(r>>2))<<24);}
   }
  }
 }
 if(output)linearFree(output);if(input)linearFree(input);
 __sync_synchronize();device_result=ok?1:-1;
}
static int service(const char*)
{
 return aptMainLoop();
}
static int reject(const char*message)
{
 static PrintConsole console;consoleInit(GFX_BOTTOM,&console);consoleClear();
 printf("\n%s\n\nPress B to exit.\n",message);
 while(aptMainLoop()){hidScanInput();if(hidKeysDown()&KEY_B)break;gfxFlushBuffers();gspWaitForVBlank();}
 return 0;
}
int sa_startup_validate(void)
{
 /* game_main starts both screens in double-buffered BGR8. Keep that
  * format until the movie or renderer takes over. */
 for(unsigned page=0;page<2;++page){
  memset(gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL),0,400*240*3);
  memset(gfxGetFramebuffer(GFX_BOTTOM,GFX_LEFT,NULL,NULL),0,320*240*3);
  gfxFlushBuffers();gfxSwapBuffers();gspWaitForVBlank();
 }
 bool available=false;
 if(R_FAILED(APT_CheckNew3DS(&available))||!available)return reject("New Nintendo 3DS family hardware is required.");
 if(R_FAILED(srvIsServiceRegistered(&available,"mvd:STD"))||!available)return reject("Required MVD hardware service is unavailable.");
 device_result=0;sa_device_white=0;
 Thread worker=threadCreate(material_probe,NULL,32*1024,0x31,-2,false);
 if(!worker)return reject("Cannot start the hardware check.");
 if(R_FAILED(threadJoin(worker,1500000000ULL))){threadDetach(worker);return reject("MVD hardware check timed out.");}
 threadFree(worker);__sync_synchronize();
 if(device_result!=1||sa_device_white!=0xffffffffu)return reject("MVD hardware conversion failed.");
 char error[384];if(!sa_install_validate("sdmc:/3ds/resa",service,error))return reject(error);
 return 1;
}
