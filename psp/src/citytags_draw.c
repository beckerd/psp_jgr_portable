#include "ge_submit.h"
#include "gpu_replay.h"
#include "ge_projection.h"
#include "citytags.h"
#include "stage_sign_offsets.h"
#include "graffiti_render.h"
#include "source_trs.h"
#include "asset_progress.h"
#include <pspkernel.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "graffiti_material.inc"
typedef struct {float u,v;unsigned colour;float x,y,z;} CityTagVertex;
static unsigned wall_totals[8];
void graffiti_wall_totals(unsigned out[8]){memcpy(out,wall_totals,sizeof wall_totals);}
static unsigned wall_cache_totals[8];
void graffiti_wall_cache_totals(unsigned out[8]){memcpy(out,wall_cache_totals,sizeof wall_cache_totals);}
static void wall_position(const float *,const float [3],float [3]);
#include "citytags_backing_offsets.inc"
static float wall_surface_offset(const GfoTemplate *t)
{
    if(t->nbones!=1)return 0;
    for(unsigned i=0;i<sizeof wall_backing_offsets/sizeof *wall_backing_offsets;i++) {
        const WallBackingOffset *o=wall_backing_offsets+i;
        if(t->bank==o->bank && t->chain==o->chain && t->index==o->index &&
           t->kind==o->kind && t->nvertex==o->vertices)return o->offset;
    }
    int small=t->kind==1 && t->nvertex==24;
    int medium=t->kind==2 && t->nvertex==42;
    int large=t->kind==3 && t->nvertex==258;
    /* The uphill construction fence's large tag crosses raised trim, not
       just a flat sign. Its near mesh protrudes .950 units through the
       authored paint; the far mesh protrudes .351. Move the complete stack
       1.25 units along its normal, leaving at least .300 units of clearance
       to both meshes. The backing audit includes the sloping trim faces. */
    if(t->bank==1 && t->chain==3 && t->index==17 && large)return 1.25f;
    /* Only paint on corrected city faces, plus the existing parked-bus
       correction. The offline surface audit checks all 302 city targets
       against every selected sign, including its alternate LOD geometry. */
    switch(t->bank) {
    case 1:
        return STAGE_SIGN_OFFSET*((t->chain==1 && small && t->index==8) || /* restaurant menu */
            (t->chain==2 && ((medium && (t->index<3 || t->index==13)) ||
             (small && (t->index==10 || t->index==11)) ||
             (large && (t->index==5 || t->index==16)))) || /* buses/bridge */
            (t->chain==3 && small && t->index<4)); /* playground */
    case 2:
        return STAGE_SIGN_OFFSET*((t->chain==0 && small && t->index==4) || /* election posters */
            (t->chain==2 && large && (t->index==19 || t->index==20))); /* factory */
    case 3:
        /* These paint stacks also overlap detached signs; follow their
           half-unit correction, preserving all existing paint layers. */
        if(t->chain==1 && ((small && t->index==14) || (large && t->index==20)))
            return STAGE_DETACHED_OFFSET;
        /* The theater fronts move 1.75 units in total. This tag spans
           two of them and needs extra clearance at oblique angles. */
        if(t->chain==2 && medium && t->index==8)return 2.75f;
        /* The lowest lit window moves 2 units. Its paint needs another
           quarter unit of clearance at the shallower camera angles. */
        if(t->chain==4 && medium && t->index==4)return 2.25f;
        return STAGE_SIGN_OFFSET*((t->chain==1 && small && (t->index==1 || t->index==2 || t->index==6)) || /* shop nameplates */
            (t->chain==3 && small && t->index==0) || /* shop advertisements */
            (t->chain==1 && ((medium && (t->index==7 || t->index==8)) ||
                            (small && t->index==12))) || /* window/storefront panels */
            (t->chain==3 && small && t->index==4) || /* door panel */
            (t->chain==4 && medium && t->index==5)); /* windows */
    default:return 0;
    }
}
static void wall_matrices(const GfoTemplate *t,const Spot *s,float matrices[64][16])
{
    /* 03e8a4 -> 235a72 draws the CNK tree in world space. The descriptor
       TRS builds the interaction volume (0c4ab4), not the visible mesh.
       Its authored root already carries placement: applying both sends
       completed car/wall tags to another part of the city. */
    const float root[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};(void)s;
    Chars bank={0};JgcChar ch={0};bank.bones=(JgcBone *)gfo_bones(t);ch.nbones=t->nbones;
    chars_mesh_matrices(&bank,&ch,-1,0,root,matrices);
    /* Corrected city faces already receive STAGE_SIGN_OFFSET at stage load;
       leaving the paint behind lets depth bias expose it intermittently.
       Move the entire paint stack, including stroke 25's
       existing artwork, away from its backing. Preserve the authored gap to the
       replacement strokes and their existing underpaint-first draw order.
       Normal builds bake this matrix once in citytags_prepare; no extra
       vertices, draw calls, allocations, or per-frame offset calculation. */
    float offset=wall_surface_offset(t);
    if(offset>0.f) {
        const GfoVertex *v=gfo_vertices(t);float p[3][3],a[3],b[3],n[3];
        for(unsigned j=0;j<3;j++)wall_position(matrices[0],v[j].pos,p[j]);
        for(unsigned k=0;k<3;k++){a[k]=p[1][k]-p[0][k];b[k]=p[2][k]-p[0][k];}
        n[0]=a[1]*b[2]-a[2]*b[1];n[1]=a[2]*b[0]-a[0]*b[2];n[2]=a[0]*b[1]-a[1]*b[0];
        float length=sqrtf(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        if(isfinite(length) && length>1e-5f)
            for(unsigned k=0;k<3;k++)matrices[0][k*4+3]+=offset*n[k]/length;
    }
}
static void wall_position(const float *m,const float pos[3],float out[3])
{
    /* Keep the original rounded FTRV adapter, but execute once at load.
       In particular, replacing double with float here changes vertices. */
    for(int k=0;k<3;k++){double x=(double)m[k*4]*pos[0];x+=(double)m[k*4+1]*pos[1];x+=(double)m[k*4+2]*pos[2];x+=m[k*4+3];out[k]=(float)x;}
}
#include "citytags_cache.inc"
void citytags_prepare(CityTags *tags,const Graffiti *g)
{
    if(!tags->image || tags->count!=(unsigned)g->n)return;
    if(!tags->worldspace)for(unsigned i=0;i<tags->count;i++) {
        const GfoTemplate *t=tags->mesh[i];float matrices[64][16];
        wall_matrices(t,g->spots+i,matrices);
        GfoVertex *v=(GfoVertex *)gfo_vertices(t);
        for(unsigned j=0;j<t->nvertex;j++) {
            float pos[3];wall_position(matrices[v[j].bone],v[j].pos,pos);
            memcpy(v[j].pos,pos,sizeof pos);
        }
        asset_progress();
    }
    tags->worldspace=1;
    if(!tags->draw_cache)tags->draw_cache=wall_cache_create(tags);
}
#include "citytags_batch.inc"
static void citytags_draw_textures(const CityTags *tags,const Graffiti *g,const ObjectView *view,const Tex2dSet *staff)
{
    if(!g || tags->count!=(unsigned)g->n || !tags->mesh || !tags->mask ||
       !tags->art[0] || !tags->art[1] || !tags->art[2])return;
    graffiti_model_identity();sceGuEnable(GU_DEPTH_TEST);sceGuDisable(GU_ALPHA_TEST);
    /* Authored paint can sit only .03 units ahead of its wall (Shibuya's
       uphill gate). That separation is below one 16-bit depth step at
       road distance. Bias only the paint by two depth-buffer units; the
       reversed GEQUAL depth test still occludes it behind nearer geometry.
       Keep the original mesh positions and restore the viewport afterward. */
    sceGuDepthOffset(GE_DECAL_DEPTH_BIAS);
    GraffitiMaterial state={0};WallBatch batch;batch.count=batch.vertices=0;
    WallCache *cache=tags->draw_cache;
    for(unsigned i=0;i<tags->count;i++) {
        const Spot *s=g->spots+i;if(!s->active || s->attached)continue;
        if(!object_tag_visible(view,s->x,s->y,s->z))continue;
        const GfoTemplate *t=tags->mesh[i];GfoProgress p={s->stroke,s->reveal,s->complete,s->started,0};
        /* Prepaint retains stroke 25; all other visibility depends only on
           stroke/reveal. Camera admission still runs above on every frame. */
        int mode=s->pretag!=0;if(!s->started && !mode)continue;
        wall_totals[0]++;
        if(cache) {
            WallCacheMesh *mesh=wall_cache_update(cache,i,t,&p,(unsigned)mode);
            const WallCacheRun *runs=wall_cache_runs(cache)+mesh->first;
            const unsigned short *indices=wall_cache_indices(cache);
            for(unsigned r=0;r<mesh->runs;r++) {
                const WallCacheRun *v=runs+r;
                WallDrawRun run={t,s,indices+v->index,v->first,v->triangles,v->kept,i};
                wall_batch_add(&batch,tags,&state,staff,&run,v->texture,v->flags);
            }
        } else {
            wall_cache_totals[3]++;
            const GfoVertex *src=gfo_vertices(t);const unsigned *material=(const void *)(src+t->nvertex);
            for(unsigned layer=0;layer<2;layer++)for(unsigned first=0;first<t->nvertex/3;) {
                unsigned end=first+1;while(end<t->nvertex/3 && !memcmp(material+first*3,material+end*3,12))end++;
                unsigned tex=material[first*3],flags=material[first*3+1];
                if(tex==1-layer) {
                    unsigned kept=graffiti_visible_vertices(&p,src+first*3,(end-first)*3,mode,graffiti_zero_alpha_discard(flags))/3;
                    WallDrawRun run={t,s,NULL,first*3,end-first,kept,i};
                    wall_batch_add(&batch,tags,&state,staff,&run,tex,flags);
                }
                first=end;
            }
        }
    }
    wall_batch_flush(&batch,tags,&state);
    sceGuDepthOffset(0);
    sceGuDepthMask(GU_FALSE);sceGuDisable(GU_BLEND);sceGuEnable(GU_CULL_FACE);sceGuDisable(GU_TEXTURE_2D);
}
void citytags_draw_view(const CityTags *tags,const Graffiti *g,const ObjectView *view)
{citytags_draw_textures(tags,g,view,NULL);}
void citytags_draw(const CityTags *tags,const Graffiti *g)
{citytags_draw_view(tags,g,NULL);}
void citytags_draw_staff(const CityTags *tags,const Graffiti *g,const Tex2dSet cards[3])
{
    if(!cards)return;
    for(unsigned i=0;i<3;i++)if(cards[i].n!=1 || !cards[i].t[0].px || cards[i].t[0].w!=512 || cards[i].t[0].h!=512)return;
    citytags_draw_textures(tags,g,NULL,cards);
}
