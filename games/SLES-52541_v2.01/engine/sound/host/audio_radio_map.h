#ifndef AUDIO_RADIO_MAP_H
#define AUDIO_RADIO_MAP_H
/* Offline 18kHz PS-ADPCM data uses 0x19000 bytes per period. The original
 * driver still addresses 0x21000-byte periods. Recreate only unused padding;
 * no sample conversion, decompression or driver time changes at runtime. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct {uint32_t logical,physical,logical_bytes,physical_bytes;} AudioRadioEntry;
typedef struct {AudioRadioEntry *entries;uint32_t count,size,physical_size;} AudioRadioMap;
static inline int audio_radio_map_open(AudioRadioMap*m,const char*path,uint32_t size)
{
 char name[2400];if(snprintf(name,sizeof name,"%s.r18",path)>=(int)sizeof name)return -1;
 FILE*f=fopen(name,"rb");if(!f)return 0;
 uint32_t h[6];int result=-1;
 if(fread(h,4,6,f)!=6||memcmp(h,"R18M",4)||h[1]!=1||!h[2]||!h[3]||h[3]>512||h[4]!=size||h[5]!=0)goto done;
 AudioRadioEntry*e=calloc(h[3],sizeof *e);if(!e)goto done;
 if(fread(e,sizeof *e,h[3],f)!=h[3]||fgetc(f)!=EOF){free(e);goto done;}
 for(unsigned i=0;i<h[3];i++){
  if(e[i].logical>h[2]||e[i].logical_bytes>h[2]-e[i].logical||e[i].logical_bytes<0x1f84u||
     e[i].physical>size||e[i].physical_bytes>size-e[i].physical||e[i].physical_bytes<0x1f84u||
     (e[i].logical_bytes-0x1f84u)%0x21000u||
     (e[i].physical_bytes-0x1f84u)/0x19000u!=(e[i].logical_bytes-0x1f84u)/0x21000u||
     (e[i].physical_bytes-0x1f84u)%0x19000u||
     (i&&(e[i].logical<e[i-1].logical+e[i-1].logical_bytes||e[i].physical<e[i-1].physical+e[i-1].physical_bytes))){free(e);goto done;}
 }
 m->entries=e;m->count=h[3];m->size=h[2];m->physical_size=size;result=1;
 done:fclose(f);return result;
}
static inline int audio_radio_read_cursor(FILE*f,const AudioRadioMap*m,uint32_t off,void*dst,uint32_t n,uint32_t*cursor)
{
 if(!m||!m->entries){
  if(((!cursor||*cursor!=off)&&fseek(f,(long)off,SEEK_SET))||fread(dst,1,n,f)!=n){if(cursor)*cursor=UINT32_MAX;return -1;}
  if(cursor)*cursor=off+n;return 0;
 }
 if(off>m->size||n>m->size-off)return -1;
 unsigned char*out=dst;
 while(n){
  unsigned lo=0,hi=m->count;
  while(lo<hi){unsigned mid=(lo+hi)/2;if(m->entries[mid].logical<=off)lo=mid+1;else hi=mid;}
  const AudioRadioEntry*e=lo?m->entries+lo-1:NULL;
  uint32_t have=0,physical=0;int zero=0;
  if(!e||off-e->logical>=e->logical_bytes){
   uint32_t end=lo<m->count?m->entries[lo].logical:m->size;have=end-off;zero=1;
  }else{
   uint32_t at=off-e->logical;
   if(at<0x1f84u){have=0x1f84u-at;physical=e->physical+at;}
   else{
    at-=0x1f84u;uint32_t period=at/0x21000u,in=at%0x21000u;
    zero=in>=0x19000u;have=(zero?0x21000u:0x19000u)-in;
    physical=e->physical+0x1f84u+period*0x19000u+in;
   }
   if(have>e->logical_bytes-(off-e->logical))have=e->logical_bytes-(off-e->logical);
  }
  if(have>n)have=n;
  if(!have)return -1;
  if(zero)memset(out,0,have);
  else {
   if(((!cursor||*cursor!=physical)&&fseek(f,(long)physical,SEEK_SET))||fread(out,1,have,f)!=have){if(cursor)*cursor=UINT32_MAX;return -1;}
   if(cursor)*cursor=physical+have;
  }
  off+=have;out+=have;n-=have;
 }
 return 0;
}
/* Unowned FILE callers retain unconditional seeking and their old contract. */
static inline int audio_radio_read(FILE*f,const AudioRadioMap*m,uint32_t off,void*dst,uint32_t n)
{return audio_radio_read_cursor(f,m,off,dst,n,NULL);}
#endif
