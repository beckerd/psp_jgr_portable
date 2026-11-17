/* Scalar ME worker. Input model/light/pose is immutable; no camera or GU
   state is borrowed. Yield after four bones or 32 vertices for audio. */
#include "prop_render_job.h"
#include "source_local_light.h"
int prop_render_step(PropMeJob *j)
{
    const Chars *c=&j->bank;const JgcChar *ch=c->chars+j->model;
    if(!j->phase) {
        int mi=j->motion<0 || !ch->nmotions ? -1:(int)ch->motion0+j->motion%(int)ch->nmotions;
        chars_sample_prepare(c,ch,mi,j->frame,&j->cursor);
        j->bone=j->batch=j->vertex=0;memset(j->valid,0,sizeof j->valid);
        if(!j->geometry_only){memcpy(j->direction,j->light.direction,sizeof j->direction);
        if(!j->light.raw_direction) {
            float *d=j->direction,n=sqrtf(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
            if(n>0)for(unsigned k=0;k<3;k++)d[k]/=n;
        }
        for(unsigned k=0;k<3;k++)j->rgb[k]=((j->light.color[0]>>(16-k*8))&255)/255.f;}
        j->phase=1;return 0;
    }
    if(j->phase==1) {
        for(unsigned work=0;work<4 && j->bone<ch->nbones;work++,j->bone++) {
            unsigned b=j->bone;CharPose pose;float local[16];
            if((j->bone_mask[0] || j->bone_mask[1]) && !(j->bone_mask[b>>5]&(1u<<(b&31))))continue;
            chars_sample_prepared(&j->cursor,b,&pose);chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
            int parent=c->bones[ch->bone0+b].parent-(int)ch->bone0;
            chars_affine_multiply_distinct(j->mats[b],parent>=0 ? j->mats[parent]:j->root,local);
        }
        if(j->bone==ch->nbones)j->phase=2;
        return 0;
    }
    if(j->batch==j->count)return 1;
    const JgcBatch *b=c->batch+j->batches[j->batch];
    if(j->geometry_only) {
        for(unsigned work=0;work<32 && j->vertex<b->n_vert;work++,j->vertex++) {
            const unsigned char *src=chars_batch_vertices(c,b)+j->vertex*c->vert_stride;
            unsigned short owner;memcpy(&owner,src+24,2);if(owner>=ch->nbones)owner=0;
            const float *m=j->mats[owner];float xyz[3];memcpy(xyz,src+12,sizeof xyz);
            float x=xyz[0],y=xyz[1],z=xyz[2];PropMeVertex *v=j->output+j->offsets[j->batch]+j->vertex;
            v->x=m[0]*x+m[1]*y+m[2]*z+m[3];v->y=m[4]*x+m[5]*y+m[6]*z+m[7];v->z=m[8]*x+m[9]*y+m[10]*z+m[11];
        }
        if(j->vertex==b->n_vert){j->vertex=0;j->batch++;}
        return j->batch==j->count;
    }
    if(!j->vertex)source_normal_palette_begin(&j->palette,j->rgb,j->light.ambient);
    for(unsigned work=0;work<32 && j->vertex<b->n_vert;work++,j->vertex++) {
        const unsigned char *src=chars_batch_vertices(c,b)+j->vertex*c->vert_stride;
        PropMeVertex v;memcpy(&v,src,sizeof v);unsigned short owner,flags;
        memcpy(&owner,src+24,2);memcpy(&flags,src+26,2);if(owner>=ch->nbones)owner=0;
        const float *m=j->mats[owner];
        if((flags&1) && !(b->flags&8)) {
            float local[3],normal[3];memcpy(normal,src+28,sizeof normal);
            source_local_light(local,j->local,j->valid,owner,m,j->direction);
            v.color=source_light_normal_colour_cached(v.color,&j->palette,local,normal,j->light.diffuse);
        }
        float x=v.x,y=v.y,z=v.z;
        v.x=m[0]*x+m[1]*y+m[2]*z+m[3];v.y=m[4]*x+m[5]*y+m[6]*z+m[7];v.z=m[8]*x+m[9]*y+m[10]*z+m[11];
        j->output[j->offsets[j->batch]+j->vertex]=v;
    }
    if(j->vertex==b->n_vert){j->vertex=0;j->batch++;}
    return j->batch==j->count;
}
