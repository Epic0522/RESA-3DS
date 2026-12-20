#ifndef SA_CONTROLS_3DS_H
#define SA_CONTROLS_3DS_H
#include <stdint.h>
#include <strings.h>
/* Name-only lookup does not decode/allocate an icon. Shared by cache pinning. */
static inline int sa_control_art_index(const char*name){
 static const char*names[]={"cross","Circle","Square","triangle","L1","R1","L2","R2","L3","R3","CONTROLLER_PS2","up","down","left","right"};
 /* LD_BEAT uses the abbreviated name for the same triangle button. */
 if(name && !strcasecmp(name,"triang"))return 3;
 if(name)for(unsigned i=0;i<15;i++)if(!strcasecmp(name,names[i]))return (int)i;
 return -1;
}
const uint8_t *sa_controls_pixels(const char*name,int menu,uint32_t*key,int*w,int*h);
const uint8_t *hle_raster_button_art(uint32_t raster,uint32_t*key,int*w,int*h);
#endif
