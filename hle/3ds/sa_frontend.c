/* Independent startup UI. No guest context, menu state or game initialization. */
#include "sa_frontend.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
SaFrontendPrefs sa_frontend_prefs={64,64,1,1,0};
char sa_frontend_save[128];
static int clamp(int x,int hi){return x<0?0:x>hi?hi:x;}
static unsigned word(const uint8_t *p){return p[0]|p[1]<<8|p[2]<<16|(unsigned)p[3]<<24;}
int sa_menu_assets(SaMenuAssets *a,const char *path){
 memset(a,0,sizeof *a);FILE*f=fopen(path,"rb");if(!f)return 0;
 fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
 if(n<12||n>8*1024*1024){fclose(f);return 0;}
 uint8_t *b=malloc(n);if(!b){fclose(f);return 0;}
 if(fread(b,1,n,f)!=(size_t)n){free(b);fclose(f);return 0;}fclose(f);
 size_t o=12;if(memcmp(b,"SAFEM01\0",8)||word(b+8)!=6)goto fail;
 for(int i=0;i<6;i++){
  if(o+12>(size_t)n)goto fail;
  unsigned w=word(b+o),h=word(b+o+4),len=word(b+o+8);o+=12;
  if(!w||!h||w>1024||h>1024||len!=w*h*4||o+len>(size_t)n)goto fail;
  a->images[i]=(SaMenuImage){b+o,w,h};o+=len;
 }
 for(int i=0;i<2;i++){if(o+208>(size_t)n)goto fail;a->widths[i]=b+o;o+=208;}
 for(int i=0;i<3;i++){
  if(o+8>(size_t)n)goto fail;unsigned rate=word(b+o),frames=word(b+o+4);o+=8;
  if(rate<8000||rate>48000||frames>96000||o+frames*4>(size_t)n)goto fail;
  a->sounds[i]=(SaMenuSound){(const int16_t*)(b+o),rate,frames};o+=frames*4;
 }
 if(o!=(size_t)n)goto fail;a->memory=b;return 1;
fail:free(b);memset(a,0,sizeof *a);return 0;
}
void sa_menu_prefs_read(const char*p){
 FILE*f=fopen(p,"r");if(!f)return;SaFrontendPrefs v=sa_frontend_prefs;
 if(fscanf(f,"SA_FRONTEND_1 %d %d %d %d %d",&v.music,&v.sfx,&v.subtitles,&v.hud,&v.invert)==5){
  v.music=clamp(v.music,64);v.sfx=clamp(v.sfx,64);v.subtitles=!!v.subtitles;v.hud=!!v.hud;v.invert=!!v.invert;sa_frontend_prefs=v;
 }fclose(f);
}
void sa_menu_prefs_write(const char*p){
 char t[512];if(snprintf(t,sizeof t,"%s.tmp",p)>=(int)sizeof t)return;
 FILE*f=fopen(t,"w");if(!f)return;SaFrontendPrefs*v=&sa_frontend_prefs;
 int ok=fprintf(f,"SA_FRONTEND_1 %d %d %d %d %d\n",v->music,v->sfx,v->subtitles,v->hud,v->invert)>0;
 if(fclose(f))ok=0;if(ok)rename(t,p);else remove(t);
}
void sa_menu_scan(SaMenuState *s,const char *root){
 char path[512];snprintf(path,sizeof path,"%s/BESLES-52541GTA50000",root);DIR*d=opendir(path);if(!d)return;
 struct dirent*e;while((e=readdir(d))&&s->count<8){
  size_t n=strlen(e->d_name);if(n<3||n>=128||strcmp(e->d_name+n-2,".b"))continue;
  char file[768];snprintf(file,sizeof file,"%s/%s",path,e->d_name);struct stat st;
  if(!stat(file,&st)&&S_ISREG(st.st_mode)&&st.st_size>51200)strcpy(s->saves[s->count++],e->d_name);
 }closedir(d);
 for(unsigned i=0;i<s->count;i++)for(unsigned j=i+1;j<s->count;j++)if(strcmp(s->saves[i],s->saves[j])>0){char t[128];strcpy(t,s->saves[i]);strcpy(s->saves[i],s->saves[j]);strcpy(s->saves[j],t);}
}
int sa_menu_input(SaMenuState*s,unsigned k){
 if(s->start)return -1;
 int rows=s->page==0?4:s->page==1?2:s->page==2?(int)s->count:s->page==3?2:s->page==4?2:1;
 if(k&SA_MENU_BACK){if(s->page==2){s->page=1;s->row=1;}else{s->page=0;s->row=s->category;}return 2;}
 if(s->page==0&&(k&(SA_MENU_LEFT|SA_MENU_RIGHT))){s->row=(s->row+4+((k&SA_MENU_RIGHT)?1:-1))%4;return 0;}
 if(k&(SA_MENU_UP|SA_MENU_DOWN)){
  if(rows)s->row=(s->row+rows+((k&SA_MENU_DOWN)?1:-1))%rows;return 0;
 }
 int dir=(k&SA_MENU_LEFT)?-1:1;
 if(s->page>=3 && (k&(SA_MENU_LEFT|SA_MENU_RIGHT|SA_MENU_OK))){
  SaFrontendPrefs*p=&sa_frontend_prefs;
  if(s->page==3){int*v=s->row?&p->sfx:&p->music;*v=clamp(*v+dir*4,64);}
  if(s->page==4){int*v=s->row?&p->hud:&p->subtitles;*v=!*v;}
  if(s->page==5)p->invert=!p->invert;
  return 0;
 }
 if(!(k&SA_MENU_OK))return -1;
 if(s->page==0){s->category=s->row;s->page=s->row==0?1:s->row+2;s->row=0;return 1;}
 if(s->page==1){if(s->row==0){sa_frontend_save[0]=0;s->start=1;}else{s->page=2;s->row=0;}return 1;}
 if(s->page==2 && s->count){strcpy(sa_frontend_save,s->saves[s->row]);s->start=1;return 1;}
 return -1;
}
static void pixel(uint8_t*b,int x,int y,int r,int g,int bl,int a){
 if((unsigned)x>=400||(unsigned)y>=240)return;uint8_t*p=b+(y*400+x)*3;
 p[0]=(r*a+p[0]*(255-a))/255;p[1]=(g*a+p[1]*(255-a))/255;p[2]=(bl*a+p[2]*(255-a))/255;
}
static void image(uint8_t*b,const SaMenuImage*i,int x,int y,int w,int h){
 for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){
  const uint8_t*p=i->rgba+((yy*i->h/h)*i->w+xx*i->w/w)*4;pixel(b,x+xx,y+yy,p[0],p[1],p[2],p[3]);
 }
}
static void text(uint8_t*b,const SaMenuAssets*a,const char*t,int x,int y,int font,float scale,int col){
 const SaMenuImage*im=&a->images[4+font];
 for(;*t;t++){
  unsigned c=(unsigned char)*t;if(c<32||c>126)continue;c-=32;
  int w=(int)(32*scale),h=(int)(40*scale);
  for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){
   const uint8_t*p=im->rgba+(((c/16)*40+(int)(yy/scale))*512+(c%16)*32+(int)(xx/scale))*4;
   pixel(b,x+xx+1,y+yy+1,0,0,0,p[3]);pixel(b,x+xx,y+yy,col,col,col,p[3]);
  }
  x+=(int)(a->widths[font][c]*scale);
 }
}
void sa_menu_render(const SaMenuAssets*a,const SaMenuState*s,uint8_t*b){
 memset(b,0,400*240*3);
 int category=s->page==0?s->row:s->category;
 /* Native back3/back5/back7/back6, anchored to the same right-hand area. */
 const SaMenuImage*bg=&a->images[category];
 if(bg->w>bg->h)image(b,bg,0,0,400,240);else image(b,bg,193,0,207,240);
 static const char*titles[]={"game","audio","display","controller"};
 text(b,a,titles[category],28,0,1,1.25f,235);
 const char*labels[8];char values[2][24];int n=0;
 int page=s->page?s->page:(category==0?1:category+2);
 if(page==1){labels[0]="NEW GAME";labels[1]="LOAD GAME";n=2;}
 else if(page==2){for(unsigned i=0;i<s->count;i++)labels[i]=s->saves[i];n=s->count;if(!n){labels[0]="NO SAVED GAMES";n=1;}}
 else if(page==3){labels[0]="RADIO VOLUME";labels[1]="SFX VOLUME";n=2;snprintf(values[0],24,"%d",sa_frontend_prefs.music);snprintf(values[1],24,"%d",sa_frontend_prefs.sfx);}
 else if(page==4){labels[0]="SUBTITLES";labels[1]="HUD MODE";n=2;strcpy(values[0],sa_frontend_prefs.subtitles?"ON":"OFF");strcpy(values[1],sa_frontend_prefs.hud?"ON":"OFF");}
 else {labels[0]="INVERT LOOK";n=1;strcpy(values[0],sa_frontend_prefs.invert?"ON":"OFF");}
 /* PAL menu table: x57; Game y150, Audio/Controller y95, Display y130. */
 int y=page==1?80:page==3||page==5?51:70;
 if(page==2)y=67;
 for(int i=0;i<n;i++){
  int yy=y+i*(page==2?18:26),col=s->page&&i==s->row?255:175;
  if(s->page&&i==s->row){for(int py=yy+18;py<yy+20;py++)for(int px=35;px<185;px++)pixel(b,px,py,255,255,255,220);}
  text(b,a,labels[i],35,yy,0,page==2?.45f:.55f,col);
  if(page>=3)text(b,a,values[i],(page==3?195:195),yy,0,.55f,col);
 }
 if(page!=2){
  static const char*cats[]={"GAME","AUDIO SETUP","DISPLAY SETUP","CONTROLLER SETUP"};
  for(int i=0;i<4;i++){
   int x=i%2?165:35,yy=190+i/2*21,col=i==category?255:140;
   text(b,a,cats[i],x,yy,0,.45f,col);
   if(!s->page&&i==category)for(int py=yy+16;py<yy+18;py++)for(int px=x;px<x+112;px++)pixel(b,px,py,255,255,255,220);
  }
 }

}
