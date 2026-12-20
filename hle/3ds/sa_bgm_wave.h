#ifndef SA_BGM_WAVE_H
#define SA_BGM_WAVE_H
/* Mono Microsoft IMA WAV, same nibble arithmetic as trilogy CImaADPCMDecoder.
 * fact limits the last block; neither FM -> LOOP nor LOOP wrap pads silence. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct {FILE*f;uint32_t data,bytes,total,read;unsigned block,at,count;int16_t pcm[8192];} SaBgmWave;
static unsigned bgm_u16(const uint8_t*p){return p[0]|p[1]<<8;}
static uint32_t bgm_u32(const uint8_t*p){return bgm_u16(p)|(uint32_t)bgm_u16(p+2)<<16;}
static int bgm_nibble(int n,int*sample,int*index){
 static const int steps[89]={7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
 int step=steps[*index],delta=step>>3;
 if(n&1)delta+=step>>2;if(n&2)delta+=step>>1;if(n&4)delta+=step;
 *sample+=(n&8)?-delta:delta;if(*sample>32767)*sample=32767;if(*sample< -32768)*sample=-32768;
 *index+=(n&4)?((n&3)+1)*2:-1;if(*index<0)*index=0;if(*index>88)*index=88;return *sample;
}
static int bgm_wave_open(SaBgmWave*w,const char*path){
 memset(w,0,sizeof *w);w->f=fopen(path,"rb");if(!w->f)return 0;
 uint8_t h[40];int format=0;
 if(fread(h,1,12,w->f)!=12||memcmp(h,"RIFF",4)||memcmp(h+8,"WAVE",4))goto bad;
 while(fread(h,1,8,w->f)==8){uint32_t n=bgm_u32(h+4);long next=ftell(w->f)+(long)n+(n&1);
  if(n>0x10000000)goto bad;
  if(!memcmp(h,"fmt ",4)){if(n<20||fread(h,1,20,w->f)!=20)goto bad;
   w->block=bgm_u16(h+12);format=bgm_u16(h)==17&&bgm_u16(h+2)==1&&bgm_u32(h+4)==24000&&w->block>=4&&w->block<=4096&&bgm_u16(h+18)==(w->block-4)*2+1;
  }else if(!memcmp(h,"fact",4)&&n>=4){if(fread(h,1,4,w->f)!=4)goto bad;w->total=bgm_u32(h);
  }else if(!memcmp(h,"data",4)){w->data=ftell(w->f);w->bytes=n;break;}
  if(fseek(w->f,next,SEEK_SET))goto bad;
 }
 if(!format||!w->data||!w->total||w->bytes%w->block||w->total>(uint64_t)(w->bytes/w->block)*((w->block-4)*2+1))goto bad;
 return 1;
bad:fclose(w->f);w->f=NULL;return 0;
}
static unsigned bgm_wave_read(SaBgmWave*w,int16_t*out,unsigned n){
 unsigned done=0;while(done<n&&w->read<w->total){
  if(w->at==w->count){uint8_t b[4096];if(fread(b,1,w->block,w->f)!=w->block)break;
   int sample=(int16_t)bgm_u16(b),index=b[2];if(index>88)break;
   unsigned k=0;w->pcm[k++]=sample;
   for(unsigned i=4;i<w->block;i++){w->pcm[k++]=bgm_nibble(b[i]&15,&sample,&index);w->pcm[k++]=bgm_nibble(b[i]>>4,&sample,&index);}w->at=0;w->count=k;
  }
  unsigned k=w->count-w->at;if(k>n-done)k=n-done;if(k>w->total-w->read)k=w->total-w->read;
  memcpy(out+done,w->pcm+w->at,k*2);w->at+=k;w->read+=k;done+=k;
 }return done;
}
#endif
