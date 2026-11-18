#ifndef JGR_GRAFFITI_RENDER_H
#define JGR_GRAFFITI_RENDER_H
#include "object_graffiti.h"
#include "ge_submit.h"

/* Paint vertices already include the owner transform. Direct GE submissions
   need a published identity even if the last actor reset only the GUM stack. */
static inline void graffiti_model_identity(void)
{
    static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();
    ge_submit_model(identity);
}

/* Exactly the nonzero-alpha cases of gfo_colour, including the alpha-zero
   first reveal step. Keep a whole triangle when ANY corner contributes:
   partially revealed edges still interpolate the original three colours. */
static inline int graffiti_vertex_visible(const GfoProgress *p,unsigned word,int mode)
{
    unsigned stroke=word>>16,start=word&65535u;
    return (mode && stroke==25) || stroke<p->stroke ||
        (stroke==p->stroke && p->reveal>start);
}
static inline int graffiti_triangle_visible(const GfoProgress *p,const GfoVertex *v,int mode)
{
    return graffiti_vertex_visible(p,v[0].reveal,mode) ||
        graffiti_vertex_visible(p,v[1].reveal,mode) ||
        graffiti_vertex_visible(p,v[2].reveal,mode);
}
/* These paint passes disable depth writes for blended materials. Only
   SRC_ALPHA / ONE_MINUS_SRC_ALPHA is proven to leave the destination
   unchanged at zero alpha. Other authored blend modes keep every triangle. */
static inline int graffiti_zero_alpha_discard(unsigned flags)
{return (flags&8u) && ((flags>>13)&7u)==4u && ((flags>>16)&7u)==5u;}
static inline unsigned graffiti_visible_vertices(const GfoProgress *p,const GfoVertex *v,
                                                 unsigned count,int mode,int discard)
{
    if(!discard)return count;
    unsigned kept=0;
    for(unsigned i=0;i<count;i+=3)if(graffiti_triangle_visible(p,v+i,mode))kept+=3;
    return kept;
}
/* Cumulative integer counters, copied only at the existing log flush. */
void graffiti_wall_totals(unsigned out[8]);
void graffiti_wall_cache_totals(unsigned out[8]);
#endif
