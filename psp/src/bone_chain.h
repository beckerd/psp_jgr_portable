#ifndef JGR_BONE_CHAIN_H
#define JGR_BONE_CHAIN_H
#include "charanim.h"
#include "charpose.h"
#include "render_math.h"
/* A point on one bone (a muzzle, a hand, a seat) needs that bone's matrix
   and the matrices of the bones above it, not the whole skeleton's. */

/* The bones a point on `bone` hangs on: the bone and every bone above it,
   one bit each (a hierarchy has 64 bones at most). */
static inline unsigned long long chars_bone_chain(const Chars *c,const JgcChar *ch,unsigned bone)
{
    unsigned long long chain=0;
    if(bone>=ch->nbones || ch->nbones>64)return 0;
    for(int at=(int)bone;at>=0;) {
        chain|=1ull<<at;
        int parent=c->bones[ch->bone0+at].parent-(int)ch->bone0;
        if(parent>=at)break; /* a bone hangs on an earlier one */
        at=parent;
    }
    return chain;
}
/* chars_attachment_matrices (charpose.c) for the bones of `chain` alone:
   the same local matrix on the same parent's, in the same order. A bone's
   matrix is its own pose on the matrix of the bone above it and takes
   nothing from the bones beside it, so these come out as they do when all
   are made; the other matrices are not written, and their poses are not
   read. `chain` holds every bone above a bone it holds (one
   chars_bone_chain or several). */
static inline void chars_attachment_chain(const Chars *c,const JgcChar *ch,const CharPose *pose,
                                          const float *root,float (*mats)[16],unsigned long long chain)
{
    if(ch->nbones>64)return;
    RenderMathState math;render_math_begin(&math);
    for(unsigned i=0;i<ch->nbones;i++) {
        if(!(chain>>i&1))continue;
        const CharPose *p=pose+i;float m[16] __attribute__((aligned(16)));
        /* Attachments evaluate every channel and always use Z-Y-X. */
        chars_local_matrix(m,0,p->pos,p->ang,p->scl);
        int parent=c->bones[ch->bone0+i].parent-(int)ch->bone0;
        render_affine_multiply(mats[i],parent>=0 ? mats[parent]:root,m);
    }
    render_math_end(&math);
}
#endif
