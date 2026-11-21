/* Shares the pedestrian worker translation unit: scalar, immutable inputs,
   private outputs. No GU SDK, profiling clocks, allocation or OS calls. */
#include "actor_render_job.h"
static void actor_command(ActorMeJob *j,ActorMeEntry *e,unsigned op,unsigned arg)
{e->commands[j->words++]=(op<<24)|(arg&0xffffffu);}
static void actor_address(ActorMeJob *j,ActorMeEntry *e,unsigned op,const void *p)
{uintptr_t a=(uintptr_t)p;actor_command(j,e,0x10,(a>>8)&0xf0000);actor_command(j,e,op,a);}
static int actor_bounds(const ActorMeJob *j,const ActorMeEntry *e,const JgcChar *ch)
{
    if(!j->have_planes || !e->bank->render_radius)return 1;
    float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};int found=0;
    for(unsigned b=0;b<ch->nbones;b++) {
        float radius=e->bank->render_radius[ch->bone0+b];if(radius<0)continue;found=1;
        for(unsigned k=0;k<3;k++) {
            const float *m=e->mats[b]+k*4;float extent=radius*(fabsf(m[0])+fabsf(m[1])+fabsf(m[2]));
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
    return 1;
}
int actor_render_step(ActorMeJob *j)
{
    if(j->next>=j->count)return 1;
    ActorMeEntry *e=j->entry+j->next;const JgcChar *ch=e->bank->chars+e->model;
    if(!j->phase) {
        e->visible=e->words=e->vertices=e->draws=0;j->bone=j->batch=j->words=j->vertex=0;
        j->texture=j->cull=j->face=j->last_texture=-1;
        int n=(int)ch->nmotions,mi=n ? ch->motion0+((e->motion%n)+n)%n:-1;
        chars_sample_prepare(e->bank,ch,mi,e->frame,&j->cursor);j->phase=1;return 0;
    }
    if(j->phase==1) {
        for(unsigned work=0;work<4 && j->bone<ch->nbones;work++,j->bone++) {
            unsigned b=j->bone;CharPose pose;float local[16];
            chars_sample_prepared(&j->cursor,b,&pose);
            chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
            int parent=j->cursor.bones[b].parent-(int)ch->bone0;
            chars_affine_multiply_distinct(e->mats[b],parent>=0 ? e->mats[parent]:e->root,local);
        }
        if(j->bone==ch->nbones)j->phase=2;
        return 0;
    }
    if(j->phase==2) {
        e->visible=actor_bounds(j,e,ch);
        if(!e->visible){j->next++;j->phase=0;return j->next==j->count;}
        j->phase=3;return 0;
    }
    /* Each immutable packet has exact one-hot u8 weights: Ninja vertices
       have one owner, even when a triangle crosses bones. Transform each
       unique record once on ME, rather than making GE evaluate every palette
       slot on each indexed reference. Keep short chunks for audio priority. */
    if(j->batch<e->nbatches) {
        const ActorMeBatch *b=e->batches+j->batch;
        if(!j->vertex)for(unsigned i=0;i<b->count;i++)for(unsigned k=0;k<12;k++) {
            /* Same low-eight-bit truncation as bone upload. */
            j->skin[i][k]=jgr_float_from_bits(jgr_float_bits(e->mats[b->bones[i]][k])&0xffffff00u);
        }
        unsigned weights=(b->count+3u)&~3u,stride=weights+sizeof(ActorMeVertex);
        for(unsigned work=0;work<ACTOR_ME_VERTICES_PER_CHUNK && j->vertex<b->nvert;work++,j->vertex++) {
            const unsigned char *p=(const unsigned char *)b->vertices+j->vertex*stride;
            unsigned word;memcpy(&word,p,4);
            unsigned slot;
            if(word)slot=(unsigned)__builtin_ctz(word)>>3;
            else {memcpy(&word,p+4,4);slot=4u+((unsigned)__builtin_ctz(word)>>3);}
            const ActorMeVertex *v=(const void *)(p+weights);const float *m=j->skin[slot];
            ActorMeVertex *out=e->out+e->vertices+j->vertex;
            out->u=v->u;out->v=v->v;out->color=v->color;
            out->x=m[0]*v->x+m[1]*v->y+m[2]*v->z+m[3];
            out->y=m[4]*v->x+m[5]*v->y+m[6]*v->z+m[7];
            out->z=m[8]*v->x+m[9]*v->y+m[10]*v->z+m[11];
        }
        if(j->vertex<b->nvert)return 0;
        if(b->draw_nidx) {
            int texture=!(b->flags&4),cull=!(b->flags&2) && !j->nocull;
            int face=!!((b->flags&8) && j->hullcw);
            if(texture!=j->texture){actor_command(j,e,0x1e,texture);j->texture=texture;}
            if(cull!=j->cull){actor_command(j,e,0x1d,cull);j->cull=cull;}
            if(cull && face!=j->face){actor_command(j,e,0x9b,face);j->face=face;}
            if(texture && b->tex!=j->last_texture) {
                uintptr_t p=(uintptr_t)b->palette,v=(uintptr_t)b->pixels;j->last_texture=b->tex;
                actor_command(j,e,0xb0,p);actor_command(j,e,0xb1,(p>>8)&0xf0000);actor_command(j,e,0xc4,b->clut_blocks);
                actor_command(j,e,0xa0,v);actor_command(j,e,0xa8,((v>>8)&0xf0000)|b->width);
                actor_command(j,e,0xb8,(31u-__builtin_clz(b->width))|((31u-__builtin_clz(b->height))<<8));
                actor_command(j,e,0xc7,b->wrap);actor_command(j,e,0xcb,0);
            }
            /* float UV, RGBA8888, world position, u16 indices; no GPU skinning. */
            actor_command(j,e,0x12,3u|(7u<<2)|(3u<<7)|(2u<<11));
            actor_address(j,e,0x02,b->indices);actor_address(j,e,0x01,e->out+e->vertices-b->draw_back);
            actor_command(j,e,0x04,((b->strip ? 4u:3u)<<16)|b->draw_nidx);
            e->draws++;
        }
        e->vertices+=b->nvert;j->vertex=0;j->batch++;
    }
    if(j->batch==e->nbatches) {
        actor_command(j,e,0x0b,0);e->words=j->words;j->next++;j->phase=0;
    }
    return j->next==j->count;
}
