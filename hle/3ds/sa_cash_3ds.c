/* LCS HUD-number atlas and spacing, native SA amount and colour. */
#include "hle_gpu.h"
#include "sa_cash_art.h"
#include <string.h>
#define CASH_DRAW_HEIGHT (SA_CASH_HEIGHT+2)
#define CASH_RASTER 0xfffffff0u
static uint8_t cash_rgba[128*32*4];
static uint8_t previous_text[13];
static int cash_left,cash_width,cash_ready;
static int glyph(unsigned ch){return ch>='0'&&ch<='9'?(int)(ch-'0'):ch=='$'?10:ch=='-'?11:-1;}
int hle_gpu_cash_text(const uint8_t *text,const uint8_t colour[4])
{
    unsigned count=0;while(count<12&&text[count]){if(glyph(text[count])<0)return 0;++count;}
    if(!count||text[count])return 0;
    uint8_t formatted[13];memcpy(formatted,text,count+1);
    /* LCS uses seven padded digits. Trim only redundant leading zeroes;
     * actual large or signed values are never truncated. */
    unsigned first=formatted[0]=='$'?1:0;
    if(formatted[first]=='-')++first;
    while(count-first>7 && formatted[first]=='0'){
        memmove(formatted+first,formatted+first+1,count-first);--count;
    }
    if(!cash_ready||memcmp(previous_text,formatted,count+1)){
        hle_gpu_forget(CASH_RASTER);memset(cash_rgba,0,sizeof cash_rgba);
        /* Keep a full outlined cell instead of overlapping neighbouring ink.
         * Select integer LCD sizes; never squeeze the final textured quad. */
        unsigned width=count<=8?10:count<=9?8:count<=10?7:6;
        unsigned advance=count<=8?9:width,x=1;
        for(unsigned i=0;i<count;++i){
            int index=glyph(formatted[i]);
            for(unsigned y=0;y<SA_CASH_HEIGHT;++y)for(unsigned xx=0;xx<width;++xx){
                /* Outer atlas row/last column sample the neighbouring cells.
                 * The authored glyph and its complete frame occupy 10x13. */
                unsigned sx=((2*xx+1)*10)/(2*width);
                unsigned sy=1+((2*y+1)*13)/(2*SA_CASH_HEIGHT);
                uint8_t sample[4];
                memcpy(sample,sa_cash_glyphs[index]+(sy*11+sx)*4,4);
                /* Requested LCD counters: one column, two rows, at both
                 * compact sizes and the regular size. Preserve outer ink. */
                unsigned hole=(4*width+5)/10;
                int upper=(index==8||index==9)&&(y==5||y==6);
                int lower=(index==6||index==8)&&(y==9||y==10);
                if(xx==hole&&(upper||lower)){
                    sample[0]=sample[1]=sample[2]=0;sample[3]=255;
                }
                if(index==11){
                    /* A minus uses the digits' 3-row stroke, centred in the
                     * same LCD cell. The shared final pass supplies its frame. */
                    unsigned ink_width=(width*5+5)/10;
                    unsigned left=(width-ink_width)/2;
                    int ink=xx>=left&&xx<left+ink_width&&y>=6&&y<=8;
                    sample[0]=sample[1]=sample[2]=ink?255:0;
                    sample[3]=ink?255:0;
                }
                const uint8_t *src=sample;
                uint8_t *dst=cash_rgba+((y+1)*128+x+xx)*4;
                /* A neighbouring cell's outline must not erase existing ink. */
                if(src[3] && (!dst[3] || src[0]>dst[0]))memcpy(dst,src,4);
            }
            x+=advance;
        }
        /* Complete black outline from actual final LCD ink. This repairs
         * diagonal 7 edges and compact-cell clipping without adding ink,
         * moving counters or thickening already valid source borders. */
        for(unsigned y=0;y<CASH_DRAW_HEIGHT;y++)for(unsigned xx=0;xx<128;xx++){
            uint8_t *p=cash_rgba+(y*128+xx)*4;
            if(p[3])continue;
            for(int dy=-1;dy<=1&&!p[3];dy++)for(int dx=-1;dx<=1;dx++){
                int nx=(int)xx+dx,ny=(int)y+dy;
                if(nx>=0&&nx<128&&ny>=0&&ny<CASH_DRAW_HEIGHT &&
                   cash_rgba[(ny*128+nx)*4]){p[3]=255;break;}
            }
        }
        unsigned left=128,right=0;
        for(unsigned y=0;y<CASH_DRAW_HEIGHT;++y)for(unsigned xx=0;xx<128;++xx)
            if(cash_rgba[(y*128+xx)*4+3]){if(xx<left)left=xx;if(xx+1>right)right=xx+1;}
        cash_left=left;cash_width=right-left;
        memcpy(previous_text,formatted,count+1);cash_ready=1;
    }
    float x=(float)(280-cash_width/2),y=137;
    if(x+cash_width>319)x=319-cash_width;
    float r=colour[0],g=colour[1],b=colour[2],a=colour[3];
    if(memchr(formatted,'-',count)){r=180;g=25;b=29;}
    float u0=cash_left/128.0f,u=(cash_left+cash_width)/128.0f,v=CASH_DRAW_HEIGHT/32.0f;
    RndVtx q[6]={
        {x,y,u0,0,r,g,b,a},{x+cash_width,y,u,0,r,g,b,a},{x+cash_width,y+CASH_DRAW_HEIGHT,u,v,r,g,b,a},
        {x,y,u0,0,r,g,b,a},{x+cash_width,y+CASH_DRAW_HEIGHT,u,v,r,g,b,a},{x,y+CASH_DRAW_HEIGHT,u0,v,r,g,b,a}};
    RndState state={.raster=CASH_RASTER,.filter=1,.src_blend=5,.dst_blend=6,.vertex_alpha=1};
    hle_gpu_bottom_view(1,1,1,0,0);
    hle_gpu_draw2(q,6,&state,cash_rgba,128,32,640,448,0);
    hle_gpu_bottom_view(0,1,1,0,0);
    return 1;
}
