/* Scalar ME call graph: immutable assets, isolated scratch and GE output.
   No GU/GUM, VFPU, allocation, clocks, OS calls or mutable renderer globals. */
#define JGR_SCALAR_CLIP_MATH 1
#include "sky_render_job.h"
#include "pose_sample.h"
#include "skyclip.h"
typedef struct {float u,v;unsigned color;float x,y,z;unsigned short bone,pad;} SkySourceVertex;
int sky_render_supported(const Chars *c,const int models[3],unsigned count)
{
    if(!c || !c->h || c->vert_stride!=28 || !count || count>SKY_ME_MODELS)return 0;
    for(unsigned slot=0;slot<count;slot++) {
        if((unsigned)models[slot]>=c->h->n_chars)return 0;
        const JgcChar *ch=c->chars+models[slot];
        if(!ch->nbones || ch->nbones>SKY_ME_BONES || ch->bone0>c->h->n_bones || ch->nbones>c->h->n_bones-ch->bone0)return 0;
        for(unsigned i=0;i<ch->nbones;i++) {
            const JgcBone *bone=c->bones+ch->bone0+i;
            if(bone->parent-(int)ch->bone0>=(int)i || bone->batch0>c->h->n_batches || bone->nbatch>c->h->n_batches-bone->batch0)return 0;
            for(unsigned k=0;k<bone->nbatch;k++) {
                const JgcBatch *b=c->batch+bone->batch0+k;
                if(b->n_vert>SKY_ME_BATCH_VERTICES || b->n_idx%3)return 0;
            }
        }
    }
    return 1;
}
int sky_render_step(SkyMeJob *j)
{
    if(j->failed || j->model>=j->count)return 1;
    const Chars *c=&j->bank;const JgcChar *ch=c->chars+j->models[j->model];
    if(j->phase==0) {
        chars_sample_prepare(c,ch,ch->nmotions ? (int)ch->motion0:-1,0,&j->cursor);
        j->bone=j->pass=j->draw_bone=j->batch_in_bone=0;j->phase=1;return 0;
    }
    if(j->phase==1) {
        for(unsigned work=0;work<4 && j->bone<ch->nbones;work++,j->bone++) {
            unsigned i=j->bone;CharPose pose;float local[16];chars_sample_prepared(&j->cursor,i,&pose);
            chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
            int parent=j->cursor.bones[i].parent-(int)ch->bone0;
            chars_affine_multiply_distinct(j->mats[i],parent>=0 ? j->mats[parent]:j->roots[j->model],local);
        }
        if(j->bone==ch->nbones)j->phase=2;
        return 0;
    }
    if(j->phase==2) {
        /* Opaque then transparent, within each original sky root. */
        for(unsigned work=0;work<8;work++) {
            if(j->draw_bone==ch->nbones) {
                if(++j->pass==2){j->model++;j->phase=0;return j->model==j->count;}
                j->draw_bone=j->batch_in_bone=0;
            }
            const JgcBone *bone=c->bones+ch->bone0+j->draw_bone;
            if(j->batch_in_bone==bone->nbatch){j->draw_bone++;j->batch_in_bone=0;continue;}
            unsigned at=bone->batch0+j->batch_in_bone++;const JgcBatch *b=c->batch+at;
            if((b->flags&1)!=j->pass || (!(b->flags&4) && b->tex>=c->h->n_tex) || !b->n_idx)continue;
            if(j->ndraws==SKY_ME_DRAWS){j->failed=1;return 1;}
            j->draws[j->ndraws]=(SkyMeDraw){j->nvertices,0,b->flags,b->tex};
            j->batch=at;j->vertex=j->triangle=0;j->phase=3;return 0;
        }
        return 0;
    }
    const JgcBatch *b=c->batch+j->batch;
    if(j->phase==3) {
        const unsigned char *source=chars_batch_vertices(c,b);
        /* Plane classification adds work per vertex; shorten this chunk so
           the added tests do not lengthen audio's preemption boundary. */
        for(unsigned work=0;work<16 && j->vertex<b->n_vert;work++,j->vertex++) {
            const SkySourceVertex *v=(const void *)(source+j->vertex*28u);JgsVert *o=j->vertices+j->vertex;
            const float *m=j->mats[v->bone<ch->nbones ? v->bone:0];
            o->u=v->u;o->v=v->v;o->color=v->color;
            o->x=m[0]*v->x+m[1]*v->y+m[2]*v->z+m[3];
            o->y=m[4]*v->x+m[5]*v->y+m[6]*v->z+m[7];
            o->z=m[8]*v->x+m[9]*v->y+m[10]*v->z+m[11];
            unsigned code=0;
            for(unsigned p=0;p<6;p++) {
                const float *plane=j->planes[p];
                float d=plane[0]*o->x+plane[1]*o->y+plane[2]*o->z+plane[3];
                if(!isfinite(d))code|=64;
                else if(d<0)code|=1u<<p;
            }
            j->outcodes[j->vertex]=code;
        }
        if(j->vertex==b->n_vert)j->phase=4;
        return 0;
    }
    const unsigned short *indices=chars_batch_indices(c,b);
    for(unsigned work=0;work<4 && j->triangle<b->n_idx;work++,j->triangle+=3) {
        JgsVert tri[3],out[27];unsigned vectors=0,any=0,all=63;
        for(unsigned k=0;k<3;k++) {
            unsigned at=indices[j->triangle+k];if(at>=b->n_vert){j->failed=1;return 1;}
            tri[k]=j->vertices[at];
            unsigned code=j->outcodes[at];any|=code;all&=code;
        }
        /* Indexed vertices share their six plane tests. Most sky triangles
           need no polygon clipping: either wholly inside or behind a plane.
           Keep the four-triangle yield bound for audio/foreground priority. */
        if(all || (any&64))continue;
        unsigned n=any ? skyclip_triangle_masked_inner(tri,j->planes,any,out,&vectors):3;
        if(n>SKY_ME_OUTPUT_VERTICES-j->nvertices){j->failed=1;return 1;}
        memcpy(j->output+j->nvertices,any ? out:tri,n*sizeof *out);j->nvertices+=n;
    }
    if(j->triangle==b->n_idx) {
        SkyMeDraw *d=j->draws+j->ndraws;d->count=j->nvertices-d->first;
        if(d->count)j->ndraws++;
        j->phase=2;
    }
    return 0;
}
