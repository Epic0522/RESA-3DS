#ifndef SA_WORLD_DETAIL_H
#define SA_WORLD_DETAIL_H
/* Only a building with an authored replacement can switch earlier. Objects
 * with no replacement (lamps, hydrants, signs), actors and cutscenes retain
 * the complete current range. Native fade and LOD-list bookkeeping follow. */
static inline float sa_world_detail_range(float native,float cap,unsigned type,unsigned lod,int cutscene)
{
    return type==1 && lod>=0x1000u && lod<0x2000000u && !cutscene ? (native<cap ? native : cap)*0.80f : native;
}
#endif
