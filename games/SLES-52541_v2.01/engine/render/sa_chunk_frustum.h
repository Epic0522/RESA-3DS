#ifndef SA_CHUNK_FRUSTUM_H
#define SA_CHUNK_FRUSTUM_H
#include <string.h>
#include <math.h>
/* Repeated chunk boxes share a model-view transform. Form its six planes
 * once, then test each box's positive corner directly in quantized space. */
typedef struct {float matrix[12],near_z,far_z,scale,plane[6][4],tolerance[6];int valid;} SaChunkFrustum;
static inline int sa_chunk_classify(SaChunkFrustum*c,const float*m,float near_z,float far_z,float scale,const int16_t*lo,const int16_t*hi){
 if(!c->valid||memcmp(c->matrix,m,48)||c->near_z!=near_z||c->far_z!=far_z||c->scale!=scale){
  for(int k=0;k<4;k++){
   float x=m[k*3],y=m[k*3+1],z=m[k*3+2];
   c->plane[0][k]=z-x;c->plane[1][k]=x;c->plane[2][k]=y;
   c->plane[3][k]=z-y;c->plane[4][k]=z;c->plane[5][k]=-z;
  }
  c->plane[4][3]-=near_z;c->plane[5][3]+=far_z;
  for(int p=0;p<6;p++)for(int k=0;k<3;k++)c->plane[p][k]*=scale;
  /* All coordinates are signed16. A conservative error allowance can be
   * bounded once per plane instead of 18 abs/add operations per box. */
  for(int p=0;p<6;p++)c->tolerance[p]=.001f+.000002f*(fabsf(c->plane[p][3])+32768.f*(fabsf(c->plane[p][0])+fabsf(c->plane[p][1])+fabsf(c->plane[p][2])));
  memcpy(c->matrix,m,48);c->near_z=near_z;c->far_z=far_z;c->scale=scale;c->valid=1;
 }
 int inside=1;
 for(int p=0;p<6;p++){
  const float*a=c->plane[p];float v=a[3];
  for(int k=0;k<3;k++){float t=a[k]*(a[k]<0?lo[k]:hi[k]);v+=t;}
  /* Rounding can only retain a boundary box, never remove visible geometry. */
  if(v < -c->tolerance[p])return 0;
  float low=a[3];for(int k=0;k<3;k++)low+=a[k]*(a[k]<0?hi[k]:lo[k]);
  if(low<c->tolerance[p])inside=0;
 }
 return inside?2:1;
}
static inline int sa_chunk_visible(SaChunkFrustum*c,const float*m,float n,float f,float s,const int16_t*l,const int16_t*h){return sa_chunk_classify(c,m,n,f,s,l,h)!=0;}
#endif
