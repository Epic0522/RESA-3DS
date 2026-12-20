#ifndef SA_SKIN_LOCAL_H
#define SA_SKIN_LOCAL_H
/* PAL local-space HAnim branch (003c2b64): inverse bind * animated matrix.
 * Keep the native operation order; the fourth RW column is flags/padding,
 * and never reaches the 3x4 GPU palette. Inputs may alias output. */
static inline void sa_skin_local_matrix(float out[12],const float bind[16],const float pose[16])
{
    float result[12];
    for(int r=0;r<4;++r)for(int k=0;k<3;++k){
        float v=pose[k]*bind[r*4];
        v+=pose[4+k]*bind[r*4+1];
        v+=pose[8+k]*bind[r*4+2];
        if(r==3)v+=pose[12+k];
        result[r*3+k]=v;
    }
    for(int k=0;k<12;++k)out[k]=result[k];
}
#endif
