#ifndef JGR_STAGE_GRAFFITI_LOD_H
#define JGR_STAGE_GRAFFITI_LOD_H
/* These four coarse replacements cut through nearby paint planes. Keep
   the detailed record instead of translating paint several world units.
   Full JRS/JGS header keys gate the exceptions; invoked only at load.
   The ordinary sector, distance, frustum and occlusion tests still apply.
   Records are one-based, matching JgsObj.pad. */
static inline int stage_graffiti_keep_near(unsigned stage,unsigned key,unsigned record)
{
    return (stage==1 && key==0xcc6c6791u && (record==927 || record==942)) ||
           (stage==3 && key==0xf543dfb7u && (record==236 || record==251));
}
#endif
