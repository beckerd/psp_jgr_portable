#ifndef JGR_GRIND_TEXTURE_LOD_H
#define JGR_GRIND_TEXTURE_LOD_H

/* PowerVR uses the original 480-line viewport for automatic mip selection.
   Compensate for the GE's 272-line viewport in its nearest 1/16 LOD step:
   log2(272/480). The neutral Dreamcast material uses D-adjust 4. */
#define GRIND_MIP_BIAS (-.8125f)
/* The placed taxi's printed roof panel uses D-adjust 3 (0.75).
   Round log2(0.75 * 272/480) once, on the GE's 1/16-step grid. */
#define GRIND_TAXI_ROOF_BIAS (-1.25f)

/* The NPC texture tier uses projected pixels per world unit on both CPUs.
   Its separate 2 px/unit outline threshold stays at the original scale. */
#define NPC_TEXTURE_PX_PER_UNIT 3.f
void chars_set_texture_stage(unsigned stage);

#endif
