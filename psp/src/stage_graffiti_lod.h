#ifndef JGR_STAGE_GRAFFITI_LOD_H
#define JGR_STAGE_GRAFFITI_LOD_H
/* Preserve the safe detailed view until the JVO verifies the city and
   the four coarse backing meshes can be corrected. */
static inline int stage_graffiti_lod_slot(unsigned stage,unsigned key,unsigned record)
{
    if(stage==1 && key==0xcc6c6791u)return record==927 ? 0:record==942 ? 1:-1;
    if(stage==3 && key==0xf543dfb7u)return record==236 ? 0:record==251 ? 1:-1;
    return -1;
}
#endif
