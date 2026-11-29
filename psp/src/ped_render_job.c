/* ME call graphs: scalar math, immutable assets, private job/output only. */
#define JGR_SCALAR_CLIP_MATH 1
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "ped_render_job.h"
#include "pose_sample.h"
#include "float_bits.h"
#include "actor_render_job.inc"
#include "prop_render_job.inc"
#include "grind_render_job.inc"
#include "grind_light_job.inc"
static void command(PedMeJob *j,PedMeEntry *e,unsigned op,unsigned arg)
{e->commands[j->words++]=(op<<24)|(arg&0xffffffu);}
static void address(PedMeJob *j,PedMeEntry *e,unsigned op,const void *p)
{uintptr_t a=(uintptr_t)p;command(j,e,0x10,(a>>8)&0xf0000);command(j,e,op,a);}
static int bounds(PedMeJob *j,PedMeEntry *e,const PedNativePlan *p)
{
    if(!j->have_planes || !e->bank->render_radius)return 1;
    const JgcChar *ch=e->bank->chars+e->model;
    float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};int found=0;
    for(unsigned b=0;b<p->nbones;b++) {
        float radius=e->bank->render_radius[ch->bone0+b];if(radius<0)continue;found=1;
        for(unsigned k=0;k<3;k++) {
            const float *m=j->mats[b]+k*4;float extent=radius*(fabsf(m[0])+fabsf(m[1])+fabsf(m[2]));
            extent+=.01f+(fabsf(m[3])+extent)*1e-5f;
            if(!isfinite(extent) || !isfinite(m[3]))return 1;
            float a=m[3]-extent,z=m[3]+extent;if(a<low[k])low[k]=a;if(z>high[k])high[k]=z;
        }
    }
    if(!found)return 1;
    for(unsigned i=0;i<6;i++) {
        const float *n=j->planes[i];float d=n[3];
        for(unsigned k=0;k<3;k++)d+=n[k]*(n[k]<0 ? low[k]:high[k]);
        if(d<-.01f)return 0;
    }
    if(j->occlusion) {
        float center[3],extent[3];
        for(unsigned k=0;k<3;k++) {
            center[k]=low[k]*.5f+high[k]*.5f;
            float a=center[k]-low[k],b=high[k]-center[k];extent[k]=a>b?a:b;
            extent[k]+=.01f+(fabsf(center[k])+extent[k])*1e-5f;
            if(!isfinite(center[k]) || !isfinite(extent[k]) || extent[k]<0)return 1;
        }
        e->occlusion=1;
        if(j->occlusion(j->occlusion_context,center,extent)){e->occlusion=3;return 0;}
    }
    return 1;
}
static void truncate_matrix(float *m)
{
#ifdef __PSP__
    for(unsigned i=0;i<12;i++)m[i]=jgr_float_from_bits(jgr_float_bits(m[i])&0xffffff00u);
#else
    (void)m;
#endif
}
int ped_render_step(PedMeJob *j)
{
    if(j->next>=j->count)return 1;
    PedMeEntry *e=j->entry+j->next;const PedNativePlan *p=(const PedNativePlan *)e->plan;
    const unsigned char *blob=e->plan;const JgcChar *ch=e->bank->chars+e->model;
    if(j->phase==0) {
        e->visible=0;e->lod=e->draws=e->triangles=e->indices=e->vertices=e->hull_triangles=e->command_words=e->occlusion=0;
        j->bone=j->run=j->point=j->vertex=j->group=j->words=0;
        j->texture_on=j->cull_on=j->front_face=j->last_texture=-1;
        float co=cosf(e->yaw),si=sinf(e->yaw);
        float root[16]={co,0,si,e->x,0,1,0,e->y,-si,0,co,e->z,0,0,0,1};memcpy(j->root,root,64);
        if(j->texture_px_per_unit>0.f && j->have_view && isfinite(j->focal) && j->focal>0) {
            float depth=-(j->view[8]*e->x+j->view[9]*(e->y+10.f)+j->view[10]*e->z+j->view[11]);
            if(isfinite(depth) && depth>0){float scale=j->focal*(272.f/480.f)/depth;e->lod=scale<2.f ? 2:scale<j->texture_px_per_unit ? 1:0;}
        }
        int motion=e->motion;float frame=e->frame;
        if(e->street) {
            const CharPedestrianAnimation *a=&e->animation;
            motion=a->route>=0 && a->route<=21 ? a->route:a->route==23 ? 22:a->route==24 ? 23:0;
            if(a->type==43 || a->type==44){motion=a->knocked>0 ? 1:0;frame=a->knocked>0 ? 120.f-a->knocked:frame;}
            else if(a->knocked>0) {
                float elapsed=120.f-a->knocked;
                if(elapsed<16){motion=a->knock_motion;frame=elapsed;}
                else if(a->type==45){motion=22;frame=elapsed-16.f;}
                else if(a->type==46){motion=23;frame=elapsed-16.f;}
                else if(a->flags && elapsed<43){motion=26;frame=elapsed-16.f;}
                else {motion=9;frame=elapsed-(a->flags ? 43.f:16.f);}
            }
        }
        int n=(int)ch->nmotions,mi=n>0 ? ch->motion0+((motion%n)+n)%n:-1;
        chars_sample_prepare(e->bank,ch,mi,frame,&j->cursor);j->phase=1;return 0;
    }
    if(j->phase==1) {
        for(unsigned work=0;work<4 && j->bone<p->nbones;work++,j->bone++) {
            unsigned b=j->bone;CharPose pose;float local[16];chars_sample_prepared(&j->cursor,b,&pose);
            chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
            int parent=j->cursor.bones[b].parent-(int)ch->bone0;
            chars_affine_multiply_distinct(j->mats[b],parent>=0 ? j->mats[parent]:j->root,local);
        }
        if(j->bone==p->nbones)j->phase=2;
        return 0;
    }
    if(j->phase==2) {
        if(!(e->opacity>0) || !bounds(j,e,p)){j->next++;j->phase=0;return j->next==j->count;}
        e->visible=1;
        for(unsigned b=0;b<p->nbones;b++)truncate_matrix(j->mats[b]);
        j->phase=3;return 0;
    }
    if(j->phase==3) {
        const PedNativePoint *positions=(const void *)(blob+p->positions);
        const PedNativeRun *runs=(const void *)(blob+p->runs);
        for(unsigned work=0;work<64 && j->run<p->nruns;) {
            const PedNativeRun *r=runs+j->run;
            unsigned n=r->count-j->point;if(n>64-work)n=64-work;
            unsigned first=r->first+j->point;const float *m=j->mats[r->owner];
            /* A run has one owner. Keep its descriptor/matrix outside the
               point loop, retaining the same 64-point audio yield bound. */
            for(unsigned at=first;at<first+n;at++) {
                const float *v=&positions[at].x;PedNativePoint *w=j->world+at;
                w->x=m[0]*v[0]+m[1]*v[1]+m[2]*v[2]+m[3];w->y=m[4]*v[0]+m[5]*v[1]+m[6]*v[2]+m[7];
                w->z=m[8]*v[0]+m[9]*v[1]+m[10]*v[2]+m[11];w->w=0;
            }
            work+=n;j->point+=n;
            if(j->point==r->count){j->run++;j->point=0;}
        }
        if(j->run==p->nruns)j->phase=4;
        return 0;
    }
    if(j->phase==4) {
        const PedNativeAttribute *a=(const void *)(blob+p->attributes);
        for(unsigned work=0;work<128 && j->vertex<p->nvertices;work++,j->vertex++) {
            unsigned i=j->vertex,*out=(unsigned *)e->out+i*6;const PedNativePoint *w=j->world+a[i].position;
            out[0]=a[i].u;out[1]=a[i].v;out[2]=a[i].color;memcpy(out+3,w,12);
        }
        if(j->vertex==p->nvertices) {
            unsigned fade=e->opacity<1.f,alpha=fade ? (unsigned)(e->opacity*255.f+.5f):255u,color=alpha*0x010101u;
            command(j,e,0x21,fade);command(j,e,0xdf,0xaa);command(j,e,0xe0,color);command(j,e,0xe1,0xffffffu-color);
            j->phase=5;
        }
        return 0;
    }
    const PedNativeGroup *groups=(const void *)(blob+p->groups);
    const PedMeMaterial *materials=(const void *)(blob+p->materials);
    for(unsigned work=0;work<8 && j->group<p->ngroups;work++,j->group++) {
        unsigned i=j->group;const PedNativeGroup *g=groups+i;
        if((g->flags&8) && (j->nohull || e->lod==2)){if(!j->nohull)e->hull_triangles+=g->triangles;continue;}
        unsigned textured=!(g->flags&4),culled=!(g->flags&2) && !j->nocull;
        int face=(g->flags&8) && j->hullcw;
        if((int)textured!=j->texture_on){command(j,e,0x1e,textured);j->texture_on=textured;}
        if((int)culled!=j->cull_on){command(j,e,0x1d,culled);j->cull_on=culled;}
        if(culled && face!=j->front_face){command(j,e,0x9b,face);j->front_face=face;}
        if(textured && g->tex!=j->last_texture) {
            j->last_texture=g->tex;
            const PedMeMaterial *t=materials+i;unsigned lod=e->lod!=0;
            uintptr_t clut=(uintptr_t)t->palette,pixels=(uintptr_t)t->pixels[lod];
            command(j,e,0xb0,clut);command(j,e,0xb1,(clut>>8)&0xf0000);command(j,e,0xc4,t->clut_blocks[lod]);
            command(j,e,0xa0,pixels);command(j,e,0xa8,((pixels>>8)&0xf0000)|t->width[lod]);
            command(j,e,0xb8,(31u-__builtin_clz(t->width[lod]))|((31u-__builtin_clz(t->height[lod]))<<8));
            command(j,e,0xc7,t->wrap);command(j,e,0xcb,0);
            if(lod) {
                if(t->pixels[0]!=t->pixels[1]){j->texture_binds++;j->source_texels+=t->width[0]*t->height[0];j->lod_texels+=t->width[1]*t->height[1];}
                else if(t->width[0]>32 && t->height[0]>16)j->texture_fallbacks++;
            }
        }
        command(j,e,0x12,3u|(7u<<2)|(3u<<7)|((unsigned)p->index_bytes<<11));
        address(j,e,0x02,blob+p->indices+g->first_index*p->index_bytes);address(j,e,0x01,e->out+g->first_vertex*24u);
        command(j,e,0x04,((g->strip?4u:3u)<<16)|g->nindices);
        e->draws++;e->triangles+=g->triangles;e->indices+=g->nindices;e->vertices+=g->nvertices;
    }
    if(j->group==p->ngroups) {
        command(j,e,0x0b,0);e->command_words=j->words;j->next++;j->phase=0;
    }
    return j->next==j->count;
}
