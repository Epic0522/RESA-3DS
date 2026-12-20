/* Offline PS-ADPCM codec; retains the original 16-byte/28-sample format. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static const int co[5][2]={{0,0},{60,0},{115,-52},{98,-55},{122,-60}};
static int clip(int x){return x<-32768?-32768:x>32767?32767:x;}
int main(int argc,char**argv){
 if(argc!=4)return 2;FILE*in=fopen(argv[2],"rb"),*out=fopen(argv[3],"wb");if(!in||!out)return 3;
 int h1=0,h2=0;
 if(!strcmp(argv[1],"decode")){
  unsigned char b[16];int16_t p[28];
  while(fread(b,1,16,in)==16){int filter=b[0]>>4,shift=b[0]&15;if(filter>4)return 4;if(shift>12)shift=9;
   for(int i=0;i<28;i++){int q=(b[2+i/2]>>(4*(i&1)))&15;if(q>=8)q-=16;int v=clip(((q*4096)>>shift)+((h1*co[filter][0]+h2*co[filter][1]+32)>>6));p[i]=v;h2=h1;h1=v;}
   if(fwrite(p,2,28,out)!=28)return 5;
  }
 }else if(!strcmp(argv[1],"encode")){
  int16_t p[28];size_t n;
  while((n=fread(p,2,28,in))){for(size_t i=n;i<28;i++)p[i]=0;
   double best=1e100;unsigned char result[16];int final1=0,final2=0;
   for(int f=0;f<5;f++){
    int peak=0,a=h1,b=h2;
    for(int i=0;i<28;i++){int d=p[i]-((a*co[f][0]+b*co[f][1]+32)>>6);if(abs(d)>peak)peak=abs(d);b=a;a=p[i];}
    int shift=12;while(shift && peak>(7*(4096>>shift)))--shift;
    unsigned char block[16]={0};block[0]=(f<<4)|shift;block[1]=2;a=h1;b=h2;double error=0;int step=4096>>shift;
    for(int i=0;i<28;i++){
     int prediction=(a*co[f][0]+b*co[f][1]+32)>>6;
     int q=(int)lrint((double)(p[i]-prediction)/step);if(q>7)q=7;if(q< -8)q=-8;
     int sample=clip(prediction+q*step),d=p[i]-sample;error+=(double)d*d;
     block[2+i/2]|=(q&15)<<(4*(i&1));b=a;a=sample;
    }
    if(error<best){best=error;memcpy(result,block,16);final1=a;final2=b;}
   }
   h1=final1;h2=final2;if(fwrite(result,1,16,out)!=16)return 5;
  }
 }else return 2;
 if(ferror(in)||fclose(out))return 6;fclose(in);return 0;
}
