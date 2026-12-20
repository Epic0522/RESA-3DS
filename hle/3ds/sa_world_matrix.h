#ifndef SA_WORLD_MATRIX_H
#define SA_WORLD_MATRIX_H
#include <string.h>
typedef struct {int valid;float basis[9],projection[16],clip[4][3];} SaWorldBasis;
/* Neighbouring unrotated buildings share the same camera-space basis. Only
 * their translation changes. Reuse the rotational product, never positions. */
static inline void sa_world_clip(SaWorldBasis*c,const float*p,const float*w,float clip[4][4])
{
 if(!c->valid||memcmp(c->basis,w,sizeof c->basis)||memcmp(c->projection,p,sizeof c->projection)){
  for(unsigned r=0;r<4;r++)for(unsigned k=0;k<3;k++)
   c->clip[r][k]=p[r]*w[k*3]+p[4+r]*w[k*3+1]+p[8+r]*w[k*3+2];
  memcpy(c->basis,w,sizeof c->basis);memcpy(c->projection,p,sizeof c->projection);c->valid=1;
 }
 for(unsigned r=0;r<4;r++){
  for(unsigned k=0;k<3;k++)clip[r][k]=c->clip[r][k];
  clip[r][3]=p[r]*w[9]+p[4+r]*w[10]+p[8+r]*w[11]+p[12+r];
 }
}
#endif
