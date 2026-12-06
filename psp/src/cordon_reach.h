#ifndef JGR_CORDON_REACH_H
#define JGR_CORDON_REACH_H
/* The police cordon's markers (0d84f0): every member of every route segment
   draws the effect model at the manager's frame. How far the model's corners
   get from a member's place, at a member scale of one, over the frames the
   manager plays: the corners in each frame, posed with the renderer's own
   keys. A member's turn keeps a length and its scale stretches it by its
   largest factor at most, so a member whose sphere of that size lies outside
   the view has nothing to draw and needs no matrix. A bank that is not one
   node of plain corners has no reach, and nothing of it is left out. */
#include <math.h>
#include <string.h>
#include "charanim.h"
#include "pose_sample.h"
static inline float cordon_marker_reach(const Chars *fx,int frames)
{
    if(!fx || !fx->h || !fx->h->n_chars || fx->vert_stride!=24 || fx->chars[0].nbones!=1)return INFINITY;
    const JgcChar *ch=fx->chars;const JgcBone *bone=fx->bones+ch->bone0;float furthest=0.f;
    for(int frame=0;frame<frames;frame++) {
        CharSampleCursor cursor;CharPose pose;float local[16];
        chars_sample_prepare(fx,ch,ch->nmotions ? (int)ch->motion0:-1,(float)frame,&cursor);
        chars_sample_prepared(&cursor,0,&pose);chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
        for(unsigned j=bone->batch0;j<bone->batch0+bone->nbatch;j++) {
            const JgcBatch *b=fx->batch+j;const unsigned char *v=chars_batch_vertices(fx,b);
            for(unsigned k=0;k<b->n_vert;k++) {
                float p[3],d2=0.f;memcpy(p,v+k*24+12,sizeof p);
                for(int axis=0;axis<3;axis++) {
                    const float *r=local+axis*4;float q=r[0]*p[0]+r[1]*p[1]+r[2]*p[2]+r[3];
                    d2+=q*q;
                }
                if(!isfinite(d2))return INFINITY;
                if(d2>furthest)furthest=d2;
            }
        }
    }
    return sqrtf(furthest);
}
/* The sphere about a member's place that holds its marker, a hundredth and a
   twentieth of a unit over the reach for the rounding of the draw's sums. */
static inline float cordon_member_radius(float reach,const float scale[3])
{return reach*fmaxf(fabsf(scale[0]),fmaxf(fabsf(scale[1]),fabsf(scale[2])))*1.01f+.05f;}
#endif
