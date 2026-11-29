#include "grind_props.h"
#include "ctrl.h"
#include "grind_lift_state.h"
#include "charpose.h"
#include "char_material_bounds.h"
#include "pose_sample.h"
#include "player_body.h"
#include "source_body.h"
#include "source_trs.h"
#include "stage_placed_draw.h"
#include "audio.h"
#include "gfx.h"
#include "grind_signs_format.h"
#include "grind_static.h"
#include "grind_piece_cache.h"
#include "prop_render_job.h"
#include "grind_work.h"
#include "fps_profile.h"
#include "fps_render_detail.h"
#include "savings_probe.h"
#include "view_probe.h"
#ifndef JGR_GRIND_GUARD
#define JGR_GRIND_GUARD 1
#endif
#ifdef __PSP__
#include <pspkernel.h>
#include <pspiofilemgr.h>
#endif
#include <pspgu.h>
#include <pspgum.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
typedef struct {float pos[3];int32_t ang[3];float scale[3];} GrindPlacement;
typedef struct {float vertices[9];unsigned bone,surface,mask,flags;} GrindTriangle;
#include "grind_light_job.h"
#if JGR_PORTABLE_ASSETS
#include "source_data_ptr_grind_props_data.inc"
#else
#include "generated/source_data/grind_props_data.inc"
#endif
#define GRIND_TRIANGLES (sizeof grind_triangles/sizeof *grind_triangles)
#define GRIND_LIGHTS (sizeof grind_lights/sizeof *grind_lights)
typedef struct {
    GrindLiftState state;float root[16],box[24],low[3],high[3];CharPose pose[6];
    ColTri floors[2][GRIND_TRIANGLES];unsigned handle,buffer,valid,sound[4],pose_frame,geometry_frame,settled;float distance2;
    CharMaterialInstance *render;GrindLiftBounds render_bounds;
} GrindLift;
typedef struct {float root[16],u,v;CharMaterialInstance *render;unsigned born;uint16_t meshes,center_first;} GrindSign;
struct GrindProps {
    Chars models,sign_models;Stage lights;Collision *collision;GrindLift lift[2];unsigned clocks[GRIND_LIGHTS],ticks;
#if GRIND_RENDER_PROFILING
    unsigned draws;
#endif
    GrindSignType sign_types[GRIND_SIGN_TYPES];GrindSignPlacement sign_places[GRIND_SIGN_PLACEMENTS];
    GrindSign signs[GRIND_SIGN_PLACEMENTS];GrindSignClock sign_clocks[GRIND_SIGN_TYPES];GrindSignKey *sign_keys;
    /* The eight bind-pose UV placements have 65 hierarchy nodes in both bank layouts. */
    float uv_centers[65][3];
    CharLight sign_normal,sign_cel,skater_cel;unsigned sign_worker_attempted,me_bytes,me_targets;
    int me_hardware;
#if JGR_GRIND_PIECE_REUSE
    GrindPieceCache *piece_cache;
#endif
    CharMaterialBounds *sign_bounds,*lift_bounds;GrindStatic *sign_static;
    GrindAdMips *ad_mips;
    uint32_t sign_active;unsigned char sign_list[GRIND_SIGN_PLACEMENTS],sign_count;int sign_sector;
    unsigned char resident[GRIND_SIGN_SECTORS];
    const unsigned *sector_masks;
    CtrlFrameClock sign_clock;
#if JGR_GRIND_PROBE
    unsigned held_sign_ticks,hold_sign_active;
    CharPose held_lift_pose[2][6];unsigned held_lift_frame[2],held_lift_valid;
#endif
#if JGR_GRIND_VIEW_TRIALS
    unsigned freeze_sign_uv,skipped_uv_steps[GRIND_SIGN_TYPES];
#endif
};
void grind_props_skater_lighting(const GrindProps *h)
{
    chars_source_lighting(h!=NULL);
    chars_scene_lighting(h ? &h->sign_normal:NULL,h ? &h->skater_cel:NULL);
}
static int grind_channel_constant(const unsigned char *keys,unsigned offset,unsigned count,unsigned bytes)
{
    for(unsigned k=1;k<count;k++)if(memcmp(keys+offset,keys+offset+k*bytes,bytes))return 0;
    return 1;
}
static void grind_signs_restore_light_rgb(GrindProps *h)
{
    /* 23471e -> 276000/275e1c submits the stage RGB at 2ae0c0 as the
       intensity polygon's base color. Material diffuse RGB is unused in
       this path. Retain alpha, authored vertex colors and ignore-light. */
    Chars *c=&h->sign_models;if(c->vert_stride!=40)return;
    for(unsigned b=0;b<c->h->n_batches;b++) {
        const JgcBatch *batch=c->batch+b;
        if(((batch->flags>>12)&3)!=1 || (batch->flags&(4|8|2048)))continue;
        unsigned char *v=chars_batch_vertices(c,batch);
        for(unsigned k=0;k<batch->n_vert;k++,v+=40) {
            unsigned short normal;memcpy(&normal,v+26,2);
            if(normal&1){unsigned color;memcpy(&color,v+8,4);color|=0x00ffffffu;memcpy(v+8,&color,4);}
        }
    }
}
/* Hidden sign layers collapse to zero area for an entire tick. Lighting
   can still be baked once if all their visible ticks use the same scale. */
static int grind_visible_scale(const CharSampleCursor *sample,const JgcChan *channel,CharPose *pose)
{
    const float (*scales)[3]=(const void *)(sample->keys+channel->off_scl);
    const float *visible=NULL;
    for(unsigned k=0;k<channel->nscl;k++){
        if(!scales[k][0] && !scales[k][1] && !scales[k][2])continue;
        if(visible && memcmp(visible,scales[k],sizeof *scales))return 0;
        visible=scales[k];
    }
    if(visible)memcpy(pose->scl,visible,sizeof *scales);
    return 1;
}
static unsigned grind_signs_prepare(GrindProps *h)
{
    Chars *c=&h->sign_models;unsigned prepared=0;
    /* Translation and UV animation cannot change directional lighting.
       Bake only models with one placement and constant linear ancestry;
       different placement orientations continue to use their own light. */
    for(unsigned t=0;t<GRIND_SIGN_TYPES;t++) {
        unsigned count=0,placement=0;
        for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)if(h->sign_places[i].type==t){count++;placement=i;}
        if(count!=1)continue;
        const GrindSignType *type=h->sign_types+t;
        for(unsigned lod=0;lod<(type->near_model==type->far_model ? 1u:2u);lod++) {
            unsigned ci=lod ? type->far_model:type->near_model;const JgcChar *ch=c->chars+ci;
            CharPose poses[64];unsigned char stable[64];if(ch->nbones>64)continue;
            CharSampleCursor sample;chars_sample_prepare(c,ch,type->keys ? -1:(int)ch->motion0,0,&sample);
            for(unsigned b=0;b<ch->nbones;b++) {
                chars_sample_prepared(&sample,b,poses+b);stable[b]=1;
                if(sample.channels) {
                    const JgcChan *channel=sample.channels+b;
                    stable[b]=grind_channel_constant(sample.keys,channel->off_ang,channel->nang,6) &&
                        grind_visible_scale(&sample,channel,poses+b);
                }
                int parent=c->bones[ch->bone0+b].parent-(int)ch->bone0;
                if(parent>=(int)b){stable[b]=0;continue;}
                if(parent>=0)stable[b]&=stable[parent];
            }
            prepared+=chars_prepare_material_light(c,ci,h->signs[placement].root,poses,stable,&h->sign_normal);
        }
    }
    /* Publish modified colors before either GE or ME can read the bank. */
    for(unsigned b=0;b<c->h->n_batches;b++)sceKernelDcacheWritebackRange(chars_batch_vertices(c,c->batch+b),c->batch[b].n_vert*c->vert_stride);
    sceKernelDcacheWritebackRange(c->batch,c->h->n_batches*sizeof *c->batch);
    return prepared;
}
static void grind_signs_prepare_blend(Chars *c)
{
    /* The glow strips add SRC_ALPHA over an opaque PVR destination.
       The PSP shares destination alpha with the shadow stencil (128 at
       the rooftop billboard). Use one for the destination multiplier
       so drawing the glow cannot darken its own underlying artwork. */
    for(unsigned i=0;i<c->h->n_batches;i++){
        JgcBatch *b=c->batch+i;
        if((b->flags&(1u|16u))!=(1u|16u))continue;
        unsigned src=(b->flags>>5)&7u,dst=(b->flags>>8)&7u;
        if(src==4 && dst==6)b->flags=(b->flags&~(7u<<8))|(1u<<8);
    }
}
static void grind_uv_centers(GrindProps *h)
{
    Chars *c=&h->sign_models;unsigned next=0;
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        const GrindSignType *t=h->sign_types+h->sign_places[i].type;
        if(!t->keys)continue;
        const JgcChar *ch=c->chars+t->near_model;
        if(ch->nbones>16 || ch->nbones>sizeof h->uv_centers/sizeof *h->uv_centers-next)continue;
        GrindSign *s=h->signs+i;s->center_first=next;next+=ch->nbones;
        float mats[64][16];chars_mesh_matrices(c,ch,-1,0,s->root,mats);
        for(unsigned b=0;b<ch->nbones;b++){
            const JgcBone *bone=c->bones+ch->bone0+b;
            float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
            for(unsigned j=0;j<bone->nbatch;j++){
                const JgcBatch *batch=c->batch+bone->batch0+j;
                const unsigned char *v=chars_batch_vertices(c,batch);
                for(unsigned k=0;k<batch->n_vert;k++,v+=c->vert_stride){
                    float pos[3];memcpy(pos,v+12,sizeof pos);
                    for(unsigned axis=0;axis<3;axis++){
                        if(pos[axis]<low[axis])low[axis]=pos[axis];
                        if(pos[axis]>high[axis])high[axis]=pos[axis];
                    }
                }
            }
            if(low[0]>high[0])continue;
            /* All 35 of these source NJS_MODEL centers match the local
               extents' midpoints within one float rounding step. */
            float center[3];for(unsigned k=0;k<3;k++)center[k]=low[k]*.5f+high[k]*.5f;
            source_point(mats[b],center,h->uv_centers[s->center_first+b]);
            s->meshes|=1u<<b;
        }
    }
}
static uint16_t grind_uv_hidden(const GrindProps *h,const GrindSign *s,const float clip[16])
{
    /* 0ff5fc passes 500 to both tree walkers. 0c9dd0 rejects when the
       individual transformed model center's forward Z exceeds that value.
       For this perspective matrix clip W is camera-space forward Z. */
    uint16_t hidden=0;
    if(clip)for(unsigned b=0,mask=s->meshes;mask;b++,mask>>=1){
        if(!(mask&1))continue;
        const float *p=h->uv_centers[s->center_first+b];
        if(clip[12]*p[0]+clip[13]*p[1]+clip[14]*p[2]+clip[15]>500.f)hidden|=1u<<b;
    }
    return hidden;
}
static unsigned grind_sign_merge_batches(GrindProps *h)
{
    /* Adjacent nodes can cross 500 independently, even where they happen
       to use the same material. Preserve those four models' node ranges. */
    unsigned char keep_nodes[GRIND_SIGN_LEGACY_MODELS]={0};
    for(unsigned i=0;i<GRIND_SIGN_TYPES;i++){
        const GrindSignType *t=h->sign_types+i;
        if(t->keys)keep_nodes[t->near_model]=1;
    }
    return chars_merge_material_ordered_nodes(&h->sign_models,keep_nodes);
}
static int grind_signs_load(GrindProps *h)
{
    GrindSignHeader head;GrindSignLight light;int result=-3;FILE *f=fopen("grind_signs.bin","rb");if(!f)return -1;
    if(fread(&head,1,sizeof head,f)!=sizeof head || memcmp(head.magic,"GSN1",4) || head.version!=GRIND_SIGN_VERSION ||
       head.types!=GRIND_SIGN_TYPES || head.placements!=GRIND_SIGN_PLACEMENTS || head.models!=h->sign_models.h->n_chars ||
       (head.models!=GRIND_SIGN_MODELS && head.models!=GRIND_SIGN_LEGACY_MODELS) ||
       head.textures!=h->sign_models.h->n_tex || head.reserved || !head.keys || head.keys>GRIND_SIGN_MAX_KEYS ||
       fread(&light,1,sizeof light,f)!=sizeof light || fread(h->sign_types,1,sizeof h->sign_types,f)!=sizeof h->sign_types ||
       fread(h->sign_places,1,sizeof h->sign_places,f)!=sizeof h->sign_places)goto done;
    h->sign_keys=malloc(head.keys*sizeof *h->sign_keys);if(!h->sign_keys){result=-2;goto done;}
    if(fread(h->sign_keys,sizeof *h->sign_keys,head.keys,f)!=head.keys || fgetc(f)!=EOF)goto done;
    for(unsigned i=0;i<GRIND_SIGN_TYPES;i++){
        const GrindSignType *t=h->sign_types+i;
        if(t->near_model>=head.models || t->far_model>=head.models || t->first_key>head.keys || t->keys>head.keys-t->first_key)goto done;
        if(t->keys){
            if(t->uv_texture>=head.textures || !t->period || t->period>100001)goto done;
            unsigned previous=0;for(unsigned k=0;k<t->keys;k++){
                unsigned time=h->sign_keys[t->first_key+k].time;if(time<previous || time>=t->period)goto done;previous=time;
            }
        }else if(!h->sign_models.chars[t->near_model].nmotions || !h->sign_models.chars[t->far_model].nmotions)goto done;
    }
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        const GrindSignPlacement *p=h->sign_places+i;if(p->type>=GRIND_SIGN_TYPES || p->sector>=GRIND_SIGN_SECTORS)goto done;
        for(unsigned k=0;k<3;k++)if(!isfinite(p->pos[k]) || !isfinite(p->scale[k]))goto done;
        source_trs(p->pos,p->ang,p->scale,h->signs[i].root);
    }
    for(unsigned k=0;k<8;k++)if(!isfinite(light.normal[k]))goto done;
    for(unsigned k=0;k<3;k++){
        if(light.normal[k]<0 || light.normal[k]>1 || !isfinite(light.cel_direction[k]))goto done;
        h->sign_normal.direction[k]=light.normal[3+k];h->sign_cel.direction[k]=light.cel_direction[k];
        h->sign_normal.color[0]|=(unsigned)(light.normal[k]*255.f)<<(16-8*k);
        for(unsigned side=0;side<2;side++){
            unsigned c=light.cel_color[side*3+k];if(c>255)goto done;h->sign_cel.color[side]|=c<<(16-8*k);
        }
    }
    h->sign_normal.diffuse=light.normal[6];h->sign_normal.ambient=light.normal[7];h->sign_cel.diffuse=1.f;
    /* 293e64 packs the first sector colour in slot 1. The PLAY emitter
       at 2945ce indexes that slot when signed intensity is positive. */
    h->skater_cel=h->sign_cel;
    h->skater_cel.color[0]=h->sign_cel.color[1];
    h->skater_cel.color[1]=h->sign_cel.color[0];
    printf("GRIND_SIGNS placements=%u types=%u models=%u textures=%u vertices=%u keys=%u\n",
        (unsigned)head.placements,(unsigned)head.types,(unsigned)head.models,(unsigned)head.textures,h->sign_models.h->n_verts,(unsigned)head.keys);
    result=0;
done:fclose(f);return result;
}
static void grind_sign_retire(GrindProps *h,unsigned i)
{
    if(h->me_bytes)chars_grind_me_forget_placement(i);
    grind_static_retire(h->sign_static,&h->sign_models,i);
    chars_material_prefetch_retire(&h->sign_models,h->signs+i);
}
const unsigned char *grind_props_residents(const GrindProps *h)
{
    return h && h->sign_sector>=0 ? h->resident:NULL;
}
void grind_props_bind_sector_masks(GrindProps *h,const unsigned *masks)
{if(h)h->sector_masks=masks;}
static void grind_set_neighbours(GrindProps *h,const Zones *zones,int sector,int create)
{
    if(h->sector_masks){
        /* JRS retains every original neighbour. The ZON1 converter capped
           lists at 65, cutting 15 entries off 35 of Grind Square's lists. */
        const unsigned *mask=h->sector_masks+sector*4;
        unsigned char self=h->resident[sector];
        for(unsigned z=0;z<GRIND_SIGN_SECTORS;z++)
            if(mask[z/32]&(1u<<(z%32)))h->resident[z]=create;
        if(create)return;
        /* JRS includes the implicit self bit. Retirement uses only explicit
           neighbours. Sector 49 actually lists itself in its ZON1 row. */
        for(int n=0;n<zones->nnb[sector];n++)if(zones->nb[sector][n]==sector)return;
        h->resident[sector]=self;
    }else{
        if(create)h->resident[sector]=1;
        for(int n=0;n<zones->nnb[sector];n++){
            unsigned z=zones->nb[sector][n];if(z<GRIND_SIGN_SECTORS)h->resident[z]=create;
        }
    }
}
int grind_props_sector(GrindProps *h,const Zones *zones,int sector)
{
    if(!h || !zones || sector<0 || sector>=zones->nzones || sector>=GRIND_SIGN_SECTORS || sector==h->sign_sector)return 0;
    /* 0f5798 adds the new sector and its neighbours, but only walks the old
       explicit neighbour list for retirement. The old sector's own tasks
       can survive until a later transition explicitly retires that sector. */
    if(h->sign_sector<0)memset(h->resident,0,sizeof h->resident);
    else grind_set_neighbours(h,zones,h->sign_sector,0);
    grind_set_neighbours(h,zones,sector,1);
    uint32_t active=0;h->sign_count=0;
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++) {
        uint32_t bit=1u<<i;
        if(h->resident[h->sign_places[i].sector]) {
            active|=bit;h->sign_list[h->sign_count++]=i;
            /* 0fc5a4 initializes frame zero; 0fc6b8's first update only
               enters state 1. Common members retain their own motion age. */
            if(!(h->sign_active&bit))h->signs[i].born=h->ticks+1;
        }else if(h->sign_active&bit)grind_sign_retire(h,i);
    }
    /* Stable authored order preserves transparent submission and the order
       of per-placement advances of each shared UV track. Neither retiring
       nor creating a sign resets those descriptors (0ff434 / 0ff5fc). */
    h->sign_active=active;h->sign_sector=sector;return 1;
}
void grind_props_me_open(GrindProps *h,unsigned budget)
{
    if(!h || h->me_bytes)return;
    h->me_bytes=chars_grind_me_open(budget);
#if JGR_GRIND_PIECE_REUSE
    if(!h->piece_cache && budget-h->me_bytes>=GRIND_PIECE_CACHE_BYTES)
        h->piece_cache=grind_piece_cache_create();
#endif
}
void grind_props_me_cancel(GrindProps *h)
{
    if(h && h->me_bytes)chars_grind_me_cancel();
}
void grind_props_me_close(GrindProps *h)
{
    if(!h)return;
    if(h->me_bytes)chars_grind_me_close();
    h->me_bytes=h->me_targets=0;
#if JGR_GRIND_PIECE_REUSE
    chars_grind_piece_scope(NULL,0);free(h->piece_cache);h->piece_cache=NULL;
#endif
}
void grind_props_reset(GrindProps *h)
{
    if(!h)return;
    grind_props_me_close(h);
    for(unsigned i=0;i<2;i++){
        GrindLift *o=h->lift+i;if(o->handle)col_surface_remove(h->collision,o->handle);
        for(unsigned k=0;k<4;k++){if(o->sound[k])audio_world_stop(o->sound[k]);o->sound[k]=0;}
        memset(&o->state,0,sizeof o->state);o->handle=o->valid=o->buffer=0;
        o->pose_frame=o->geometry_frame=~0u;o->settled=0;
    }
    memset(h->clocks,0,sizeof h->clocks);h->ticks=0;
#if GRIND_RENDER_PROFILING
    h->draws=0;
#endif
    h->sign_clock=(CtrlFrameClock){0};
    memset(h->sign_clocks,0,sizeof h->sign_clocks);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        if(h->sign_active&(1u<<i))grind_sign_retire(h,i);
        h->signs[i].u=h->signs[i].v=0;h->signs[i].born=1;
    }
    h->sign_active=h->sign_count=0;h->sign_sector=-1;
#if JGR_GRIND_PROBE
    h->hold_sign_active=h->held_sign_ticks=h->held_lift_valid=0;
#endif
#if JGR_GRIND_VIEW_TRIALS
    h->freeze_sign_uv=0;memset(h->skipped_uv_steps,0,sizeof h->skipped_uv_steps);
#endif
}
void grind_props_free(GrindProps **owner)
{if(owner && *owner){GrindProps *h=*owner;
#if GRIND_RENDER_PROFILING
    unsigned work[2][4]={{0}};
#endif
    chars_material_instance_scope(NULL,0);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS+2;i++){
        unsigned lift=i>=GRIND_SIGN_PLACEMENTS;
        CharMaterialInstance *p=lift?h->lift[i-GRIND_SIGN_PLACEMENTS].render:h->signs[i].render;
#if GRIND_RENDER_PROFILING
        unsigned w[4];chars_material_instance_work(p,w);
        for(unsigned k=0;k<4;k++)work[lift][k]+=w[k];
#endif
        chars_material_instance_free(p);
    }
#if GRIND_RENDER_PROFILING
    printf("GRIND_PREPARATION signs_build=%u signs_reuse=%u signs_visibility_reuse=%u signs_guard_reuse=%u lifts_build=%u lifts_reuse=%u lifts_visibility_reuse=%u lifts_guard_reuse=%u\n",
        work[0][0],work[0][1],work[0][2],work[0][3],work[1][0],work[1][1],work[1][2],work[1][3]);
#endif
    grind_props_reset(h);chars_free(&h->models);chars_free(&h->sign_models);grind_ad_mips_free(h->ad_mips);grind_static_free(h->sign_static);free(h->lift_bounds);free(h->sign_bounds);free(h->sign_keys);stage_free(&h->lights);free(h);*owner=NULL;}}
int grind_props_load(GrindProps **owner,Collision *collision)
{
    grind_props_free(owner);GrindProps *h=calloc(1,sizeof *h);if(!h)return -2;h->collision=collision;
#if JGR_TEST_GRIND_ME
    h->me_hardware=1;
#elif defined(__PSP__)
    h->me_hardware=sceIoDevctl("kemulator:",3,NULL,0,NULL,0)<0;
#endif
    int error=chars_load_sections(&h->sign_models,"grind_signs.jgc");
    if(!error)error=chars_load_sharing(&h->models,"grind_lifts.jgc",&h->sign_models,1);
    if(!error && (h->models.h->n_chars!=2 || h->models.chars[0].nbones!=6 || h->models.chars[1].nbones!=6 || h->models.motions[0].nframes!=226))error=-3;
    if(!error){error=stage_load(&h->lights,"grind_lights.jgs");}
    if(!error)error=grind_signs_load(h);
    if(error){grind_props_free(&h);return error;}
    grind_uv_centers(h);
    grind_signs_restore_light_rgb(h);
    unsigned binding=grind_static_source_hash(&h->sign_models,2166136261u);
    /* GSP2/3 replace moving light with frame-zero colours and omit the
       ticker reflections. Use the source materials for all installations. */
    grind_signs_mark_depth(&h->sign_models,NULL,binding);
    grind_signs_prepare_blend(&h->sign_models);
    unsigned lit=grind_signs_prepare(h);
    unsigned merged=grind_sign_merge_batches(h);
    h->lift_bounds=chars_material_bounds_create(&h->models);
    h->sign_bounds=chars_material_bounds_create(&h->sign_models);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        const GrindSignType *t=h->sign_types+h->sign_places[i].type;
        unsigned a=h->sign_models.chars[t->near_model].nbones,b=h->sign_models.chars[t->far_model].nbones;
        h->signs[i].render=chars_material_instance_create(a>b?a:b);
    }
    for(unsigned i=0;i<2;i++)h->lift[i].render=chars_material_instance_create(6);
    h->ad_mips=grind_ad_mips_create(&h->sign_models,binding);
    printf("GRIND_SIGNS prepared_light_vertices=%u merged_batches=%u remaining_batches=%u\n",lit,merged,h->sign_models.h->n_batches);
    unsigned mesh[6];int restored=stage_restore_light_mesh(&h->lights,mesh);
    printf("LIGHT_MESH restored=%d triangles=%u/%u objects=%u\n",restored,mesh[0],mesh[1],mesh[4]);
    for(unsigned i=0;i<2;i++){const GrindPlacement *p=grind_placements+i;source_trs(p->pos,p->ang,p->scale,h->lift[i].root);}
    grind_props_reset(h);*owner=h;return 0;
}
static void grind_collision_matrix(GrindLift *o,const CharPose *bind,const int *parents,unsigned count,float matrices[6][16])
{
    for(unsigned b=0;b<count;b++){
        CharPose p=bind[b];const CharPose *v=o->pose+b;
        if(v->keyed&1)memcpy(p.pos,v->pos,12);
        if(v->keyed&2)memcpy(p.ang,v->ang,12);
        if(v->keyed&4)memcpy(p.scl,v->scl,12);
        int32_t angles[3]={p.ang[0],p.ang[1],p.ang[2]};
        memcpy(matrices[b],parents[b]<0 ? o->root:matrices[parents[b]],64);
        source_trs_apply(p.pos,angles,p.scl,matrices[b],player_fsca_sin);
    }
}
static int grind_geometry(GrindProps *h,GrindLift *o)
{
    /* A stopped lift owns immutable contact geometry. Publish zero motion
       once after stopping; further ticks reuse the collision broadphase. */
    if(o->valid && o->handle && o->geometry_frame==o->state.frame){
        if(!o->settled){
            if(!col_surface_publish(h->collision,o->handle,o->floors[o->buffer],o->floors[o->buffer],GRIND_TRIANGLES))return -4;
            o->settled=1;
        }
        return 0;
    }
    float matrices[6][16];grind_collision_matrix(o,grind_floor_bind,grind_floor_parents,6,matrices);
    unsigned next=o->buffer^1u;
    for(unsigned i=0;i<GRIND_TRIANGLES;i++){
        const GrindTriangle *s=grind_triangles+i;ColTri *d=o->floors[next]+i;
        d->surf=s->surface;d->mask=s->mask;d->dbl=s->flags;d->src=0;
        for(unsigned v=0;v<3;v++)source_point(matrices[s->bone],s->vertices+v*3,d->v+v*3);
    }
    if(!o->valid)memcpy(o->floors[o->buffer],o->floors[next],sizeof o->floors[0]);
    if(o->handle){if(!col_surface_publish(h->collision,o->handle,o->floors[next],o->floors[o->buffer],GRIND_TRIANGLES))return -4;}
    else {o->handle=col_surface_add(h->collision,o->floors[next],o->floors[o->buffer],GRIND_TRIANGLES);if(!o->handle)return -4;}
    o->valid=1;o->buffer=next;o->geometry_frame=o->state.frame;o->settled=0;
    grind_collision_matrix(o,grind_body_bind,grind_body_parents,5,matrices);
    for(int k=0;k<3;k++){o->low[k]=INFINITY;o->high[k]=-INFINITY;}
    for(unsigned v=0;v<8;v++){
        source_point(matrices[0],grind_box+v*3,o->box+v*3);
        for(int k=0;k<3;k++){float a=o->box[v*3+k];if(a<o->low[k])o->low[k]=a;if(a>o->high[k])o->high[k]=a;}
    }
    return 0;
}
static void grind_lift_pose(GrindProps *h,GrindLift *o)
{
    if(o->pose_frame==o->state.frame)return;
    CharSampleCursor sample;chars_sample_prepare(&h->models,h->models.chars,0,o->state.frame,&sample);
    for(unsigned b=0;b<6;b++)chars_sample_prepared(&sample,b,o->pose+b);
    o->pose_frame=o->state.frame;
}
/* EVENT cameras and the free viewer skip player physics. The original sign
   tasks still advance at 30 Hz; UV-scrolling signs have separate clocks. */
void grind_props_animate_signs(GrindProps *h,float dt)
{
    if(h)h->ticks+=ctrl_frame_steps(&h->sign_clock,dt);
}
int grind_props_tick(GrindProps *h,const Player *p)
{
    if(!h)return 0;h->ticks++;
    for(unsigned i=0;i<2;i++){
        GrindLift *o=h->lift+i;const float *pos=grind_placements[i].pos;
        float dx=p->x-pos[0],dy=p->y-pos[1],dz=p->z-pos[2];
        o->distance2=(dx*dx+dy*dy)+dz*dz;
        if(p->reset_query)o->state.contact=0;
        int sound=grind_lift_step(&o->state,p->y,dx*dx+dz*dz);
        if((o->state.phase==3 || sound==46) && o->sound[0]){audio_world_stop(o->sound[0]);o->sound[0]=0;}
        for(unsigned k=0;k<4;k++)if(o->sound[k] && audio_world_finished(o->sound[k])){audio_world_stop(o->sound[k]);o->sound[k]=0;}
        if(sound>=45 && !o->sound[sound-45] && !p->sound_blocked)o->sound[sound-45]=audio_world_sound(sound,pos);
        /* Nearby collision needs the current pose on every physics tick.
           A distant lift only needs one if a rendered view actually uses it.
           Its original state machine and sound clock still advance normally. */
        if(o->distance2<250000.f){grind_lift_pose(h,o);int error=grind_geometry(h,o);if(error)return error;}
        else if(o->handle){col_surface_remove(h->collision,o->handle);o->handle=o->valid=0;}
    }
    return 0;
}
void grind_props_contacts(GrindProps *h,const Player *p)
{
    if(!h || p->reset_query || !p->pose_valid)return;
    float pos[3]={p->x,p->y,p->z},reach=player_body_reach(p);unsigned nearby=0;
    for(unsigned i=0;i<2;i++)if(h->lift[i].handle){
        GrindLift *o=h->lift+i;int outside=0;
        for(int k=0;k<3;k++)if(pos[k]+reach<o->low[k] || pos[k]-reach>o->high[k])outside=1;
        if(!outside)nearby|=1u<<i;
    }
    if(!nearby)return;float matrices[20][16];if(player_body_matrices(p,matrices)<0)return;
    for(unsigned b=0;b<20;b++){
        const float *source=PLAYER_BODY[p->pose_model][b].sphere;if(source[3]<=0)continue;
        float sphere[4];source_point(matrices[b],source,sphere);sphere[3]=source[3];
        for(unsigned i=0;i<2;i++)if((nearby&(1u<<i)) && source_body_box_sphere(h->lift[i].box,sphere))h->lift[i].state.contact=1;
    }
}
static unsigned grind_sign_model(const GrindSignType *t,const GrindSignPlacement *p,const float eye[3])
{
    /* 0ff5fc always submits the detailed UV-scrolling sign. Only the
       skeletal dispatcher 0fc7c4 selects a tree by camera distance. */
    if(t->keys || t->near_model==t->far_model)return t->near_model;
    float dx=eye[0]-p->pos[0],dy=eye[1]-p->pos[1],dz=eye[2]-p->pos[2];
    return (dx*dx+dy*dy)+dz*dz>=62500.f ? t->far_model:t->near_model;
}
static unsigned grind_sign_draw_model(const GrindProps *h,const GrindSignType *t,const GrindSignPlacement *p,const float eye[3])
{
#if JGR_GRIND_LOD_TRIALS
    float threshold=savings_probe_sign_lod2(62500.f);
    if(!t->keys && threshold!=62500.f && t->near_model!=t->far_model) {
        float dx=eye[0]-p->pos[0],dy=eye[1]-p->pos[1],dz=eye[2]-p->pos[2];
        float distance=(dx*dx+dy*dy)+dz*dz;
        if(!(distance>=threshold))return t->near_model;
        if(distance>=62500.f)return t->far_model;
        const Chars *c=&h->sign_models;
        if(!c->h || t->far_model>=c->h->n_chars)return t->near_model;
        const JgcChar *ch=c->chars+t->far_model;
        for(unsigned k=0;k<ch->nbones;k++) {
            const JgcBone *bone=c->bones+ch->bone0+k;
            for(unsigned b=bone->batch0;b<bone->batch0+bone->nbatch;b++)
                if(c->batch[b].n_vert>=3 && c->batch[b].n_idx>=3) {
                    return t->far_model;
                }
        }
    }
#else
    (void)h;
#endif
    return grind_sign_model(t,p,eye);
}
static unsigned grind_sign_ticks(GrindProps *h)
{
#if JGR_GRIND_PROBE
    int hold=savings_probe_hide(SAVINGS_HOLD_GRIND_SIGNS);
#if JGR_GRIND_VIEW_TRIALS
    unsigned freeze=savings_probe_mode()==SAVINGS_FREEZE_GRIND_SIGNS;
    /* On return to normal, restore the exact shared clock. Every admitted
       placement can advance its type's track once per drawn frame. */
    if(h->freeze_sign_uv && !freeze)for(unsigned i=0;i<GRIND_SIGN_TYPES;i++){
        const GrindSignType *t=h->sign_types+i;
        for(unsigned n=h->skipped_uv_steps[i];n;n--)
            grind_sign_uv_step(h->sign_clocks+i,t,h->sign_keys+t->first_key);
        h->skipped_uv_steps[i]=0;
    }
    h->freeze_sign_uv=freeze;hold|=freeze;
#endif
    if(hold && !h->hold_sign_active)h->held_sign_ticks=h->ticks;
    h->hold_sign_active=hold;
    return hold ? h->held_sign_ticks:h->ticks;
#else
    return h->ticks;
#endif
}
static uint32_t grind_probe_hidden_signs(void)
{
#if JGR_GRIND_VIEW_TRIALS
    /* Zero-based placements in the source bank. Other camera positions
       can see these signs, so this omission is a diagnostic ceiling. */
    if(savings_probe_mode()==SAVINGS_NO_OCCLUDED_SIGN_GROUP)
        return (1u<<21)|(1u<<22)|(1u<<29);
#endif
    return 0;
}
static unsigned grind_sign_frame(const GrindSign *s,unsigned ticks,unsigned frames)
{
    int32_t age=(int32_t)(ticks-s->born);
    return frames && age>0 ? (unsigned)age%frames:0;
}
void grind_props_early_prefetch(GrindProps *h,const float eye[3],const float planes[6][4])
{
    if(!h || !h->sign_static || h->me_hardware)return;
    GRIND_SCOPE(queue_scope,GRIND_SIGN_QUEUE);
    grind_static_poll(&h->sign_models);
    if(savings_probe_hide(SAVINGS_NO_GRIND_SIGNS) || savings_probe_hide(SAVINGS_SIGN_CPU))return;
    unsigned tick=grind_sign_ticks(h),best[2]={~0u,~0u},cost[2]={0,0},models[2]={0,0},frames[2]={0,0};
    uint32_t hidden=grind_probe_hidden_signs();
    /* Spend the bounded two-job pool on the largest visible moving pieces.
       The renderer still applies the original object-circle gates. */
    for(unsigned a=0;a<h->sign_count;a++) {unsigned i=h->sign_list[a];
        const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
        if(t->keys || (hidden&(1u<<i)) || !savings_probe_sign_draw(t->type))continue;
        unsigned model=grind_sign_draw_model(h,t,p,eye),work=grind_static_work(h->sign_static,i,model,planes);
        if(!work || work>PROP_ME_VERTICES)continue;
        const JgcChar *ch=h->sign_models.chars+model;unsigned n=h->sign_models.motions[ch->motion0].nframes;
        unsigned frame=grind_sign_frame(h->signs+i,tick,n);
        if(work>cost[0]){best[1]=best[0];cost[1]=cost[0];models[1]=models[0];frames[1]=frames[0];
            best[0]=i;cost[0]=work;models[0]=model;frames[0]=frame;}
        else if(work>cost[1]){best[1]=i;cost[1]=work;models[1]=model;frames[1]=frame;}
    }
    if(!cost[0])return;
    if(!h->sign_worker_attempted){h->sign_worker_attempted=1;chars_material_prefetch_open(&h->sign_models);}
    for(unsigned i=0;i<2;i++)if(cost[i])grind_static_prefetch(h->sign_static,&h->sign_models,best[i],models[i],h->signs[best[i]].root,frames[i],&h->sign_normal);
}
static unsigned grind_visual_targets(const GrindProps *h,int hide_draws,int hide_signs)
{
    if(!h->me_hardware && !h->me_bytes)return 0;
    unsigned mode=savings_probe_mode();
    unsigned targets=GRIND_SIGNS_ON_ME|GRIND_LIFTS_ON_ME|GRIND_LIGHTS_ON_ME;
    if(mode==SAVINGS_GRIND_ME_CPU)targets=0;
    if(mode==SAVINGS_GRIND_ME_SIGNS_ONLY)targets=GRIND_SIGNS_ON_ME;
    if(mode==SAVINGS_GRIND_ME_LIFTS_ONLY)targets=GRIND_LIFTS_ON_ME;
    if(mode==SAVINGS_GRIND_ME_LIGHTS_ONLY)targets=GRIND_LIGHTS_ON_ME;
    if(hide_draws)targets=0;
    if(hide_signs || mode==SAVINGS_SIGN_CPU)targets&=~GRIND_SIGNS_ON_ME;
    if(mode==SAVINGS_NO_GRIND_LIFTS || mode==SAVINGS_HOLD_LIFTS)targets&=~GRIND_LIFTS_ON_ME;
    if(mode==SAVINGS_NO_GRIND_LIGHTS)targets&=~GRIND_LIGHTS_ON_ME;
    return targets;
}
static void grind_lifts_prepare_view(GrindPropsView *view,const float eye[3])
{
    GrindProps *h=view->props;
    view->lifts[0].model=view->lifts[1].model=UINT_MAX;
    if(!h->models.h || view->hide_draws || savings_probe_hide(SAVINGS_NO_GRIND_LIFTS))return;
#if JGR_GRIND_PROBE
    if(!savings_probe_hide(SAVINGS_HOLD_LIFTS))h->held_lift_valid=0;
#endif
    chars_world_frustum(view->planes);
    for(unsigned i=0;i<2;i++) {
        const float *p=grind_placements[i].pos;float dx=eye[0]-p[0],dy=eye[1]-p[1],dz=eye[2]-p[2];
        /* 0f8724's medium-circle gate precedes its 500-unit LOD test. */
        if(!object_circle_visible(view->medium,p[0],p[1],p[2]))continue;
        unsigned lod=((dx*dx+dy*dy)+dz*dz)>=250000.f;
        if(!chars_actor_visible(&h->models,(int)lod,h->lift[i].root))continue;
        if(h->me_targets&GRIND_LIFTS_ON_ME){
            const GrindLift *lift=h->lift+i;
            view->lifts[i].model=lod;view->lifts[i].frame=lift->state.frame;
            view->lifts[i].pose=lift->pose_frame==lift->state.frame ? lift->pose:NULL;
            continue;
        }
        grind_lift_pose(h,h->lift+i);
        const CharPose *pose=h->lift[i].pose;unsigned pose_frame=h->lift[i].pose_frame;
#if JGR_GRIND_PROBE
        if(savings_probe_hide(SAVINGS_HOLD_LIFTS)) {
            if(!(h->held_lift_valid&(1u<<i))){memcpy(h->held_lift_pose[i],pose,sizeof h->held_lift_pose[i]);h->held_lift_frame[i]=pose_frame;h->held_lift_valid|=1u<<i;}
            pose=h->held_lift_pose[i];pose_frame=h->held_lift_frame[i];
        }
#endif
        /* The moving cabin occupies only part of its full travel envelope.
           Use the same posed bounds and matrices as both material passes. */
        if(!grind_lift_pose_visible(&h->models,lod,h->lift[i].root,pose,pose_frame,h->lift[i].render,
                                    h->lift_bounds,&h->lift[i].render_bounds))continue;
        view->lifts[i].pose=pose;view->lifts[i].frame=pose_frame;view->lifts[i].model=lod;
    }
    chars_world_frustum(NULL);
}
void grind_props_prepare_view(GrindPropsView *view,GrindProps *h,const float eye[3],const float planes[6][4],
                              const float clip[16],const ObjectView *medium,const ObjectView *large)
{
    view->props=h;view->sign_count=0;
    if(!h)return;
    view->planes=planes;view->clip=clip;view->medium=medium;
    /* Same conservative +/-6 NDC guard used by city geometry: its maximum
       screen X is 3488, within the GE's 0..4096 coordinate range. */
    float (*guard)[4]=view->guard;view->guard_valid=0;
    if(JGR_GRIND_GUARD && clip && planes){
        int valid=1;
        for(unsigned p=0;p<6;p++){
            float n=0,scale=p<4?1.f/6.f:1.f,sign=p&1?-1.f:1.f;
            for(unsigned k=0;k<4;k++){guard[p][k]=clip[12+k]+sign*scale*clip[p/2*4+k];if(k<3)n+=guard[p][k]*guard[p][k];}
            n=sqrtf(n);if(!(n>0) || !isfinite(n)){valid=0;break;}
            for(unsigned k=0;k<4;k++){guard[p][k]/=n;if(!isfinite(guard[p][k]))valid=0;}
        }
        view->guard_valid=valid;
    }
    view->hide_draws=view_mode_hides(view_probe_mode(),VIEW_NO_SPECIAL_SCENERY);
    view->hide_signs=view->hide_draws || savings_probe_hide(SAVINGS_NO_GRIND_SIGNS);
    h->me_targets=grind_visual_targets(h,view->hide_draws,view->hide_signs);
    FPS_PROP_PHASE(FPS_PROP_GRIND_LIFTS);
    grind_lifts_prepare_view(view,eye);
    FPS_PROP_PHASE(FPS_PROP_GRIND_SIGNS);
    unsigned ticks=grind_sign_ticks(h);
    uint32_t hidden=grind_probe_hidden_signs();
    for(unsigned a=0;a<h->sign_count;a++) {
        unsigned i=h->sign_list[a];
        const GrindSignPlacement *p=h->sign_places+i;
        const GrindSignType *t=h->sign_types+p->type;
        int draw=!view->hide_signs && !(hidden&(1u<<i)) && savings_probe_sign_draw(t->type);
        /* Hidden scrolling signs still advance their shared track if the
           source circle admits them. Keep those entries in placement order. */
        if(!draw && !t->keys)continue;
        if(!object_circle_visible(t->keys?medium:large,p->pos[0],p->pos[1],p->pos[2]))continue;
        unsigned model=draw ? grind_sign_draw_model(h,t,p,eye):UINT8_MAX;
        unsigned frame=0;
        if(draw && !t->keys) {
            const JgcChar *ch=h->sign_models.chars+model;
            frame=grind_sign_frame(h->signs+i,ticks,h->sign_models.motions[ch->motion0].nframes);
        }
        uint16_t hidden_meshes=0;
        if(draw && t->keys && h->signs[i].meshes){
            hidden_meshes=grind_uv_hidden(h,h->signs+i,clip);
            if(hidden_meshes==h->signs[i].meshes)model=UINT8_MAX;
        }
        unsigned slot=view->sign_count++;
        view->signs[slot].hidden_meshes=hidden_meshes;
        view->signs[slot].placement=i;view->signs[slot].model=model;view->signs[slot].frame=frame;
    }
}
void grind_props_me_offer(const GrindPropsView *v,const float camera[16])
{
    GrindProps *h=v->props;
    if(!h)return;
    if(!h->me_bytes)return;
    unsigned targets=chars_grind_me_begin(camera,v->planes,v->guard_valid ? v->guard:NULL,
                                          &h->sign_normal,&h->sign_cel,h->me_targets,savings_probe_grind_me_every_frame(),v->clip);
    if(!targets)return;
    /* Submit in consumption order. UV clocks stay on the game thread and
       the draw consumer binds each placement's current offset. */
    if(targets&GRIND_LIFTS_ON_ME)for(unsigned i=0;i<2;i++){
        if(v->lifts[i].model==UINT_MAX)continue;
        unsigned model=v->lifts[i].model;
        const JgcChar *ch=h->models.chars+model;
        chars_grind_me_add(GRIND_SIGN_PLACEMENTS+i,&h->models,model,h->lift[i].root,
                           ch->nmotions ? (int)ch->motion0:-1,v->lifts[i].frame,v->lifts[i].pose,
                           0,h->lift_bounds,v->guard_valid,NULL);
    }
    /* A ready cabin can start while the main thread snapshots the signs. */
    if(targets&GRIND_LIFTS_ON_ME)chars_grind_me_kick(GRIND_LIFTS_ON_ME);
    if(targets&GRIND_SIGNS_ON_ME)for(unsigned a=0;a<v->sign_count;a++){
        unsigned i=v->signs[a].placement,model=v->signs[a].model;
        if(model==UINT8_MAX)continue;
        GrindSign *s=h->signs+i;
        const GrindSignType *type=h->sign_types+h->sign_places[i].type;
        const JgcChar *ch=h->sign_models.chars+model;
        int motion=!type->keys && ch->nmotions ? (int)ch->motion0:-1;
        chars_grind_me_add(i,&h->sign_models,model,s->root,motion,v->signs[a].frame,NULL,
                           v->signs[a].hidden_meshes,h->sign_bounds,0,
                           (type->type==17 || type->type==32) ? s:NULL);
    }
    if(targets&GRIND_SIGNS_ON_ME)chars_grind_me_kick(GRIND_SIGNS_ON_ME);
    if(targets&GRIND_LIGHTS_ON_ME)
        stage_grind_lights_offer(&h->lights,v->clip,v->medium,grind_lights,h->clocks,GRIND_LIGHTS);
}
void grind_props_prefetch(const GrindPropsView *view)
{
    GrindProps *h=view->props;
    if(!h || view->hide_signs || (h->me_targets&GRIND_SIGNS_ON_ME))return;
    FPS_PROP_PHASE(FPS_PROP_GRIND_SIGNS);
    FPS_RENDER_DETAIL(sign_detail,FPS_RENDER_HOUSE_OTHER);
    if(h->sign_static)return;
    /* Optional worker memory comes after the city's intro/cast allocations.
       A small-memory PSP keeps CPU cache warmup if it cannot fit. Do not
       retry a failed allocation every frame. */
    chars_scene_lighting(&h->sign_normal,&h->sign_cel);
    /* Six stationary UV signs fit the existing cache at either LOD.
       The optional ME job never delays drawing; a late job uses CPU fallback.
       No animation prediction, stale lighting or additional draw pass. */
    for(unsigned a=0;a<view->sign_count;a++) {unsigned i=view->signs[a].placement;
        const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
        if((t->type!=17 && t->type!=32) || view->signs[a].model==UINT8_MAX)continue;
        if(!h->sign_worker_attempted){h->sign_worker_attempted=1;chars_material_prefetch_open(&h->sign_models);}
        chars_material_cache_scope(h->signs+i,1);
        chars_material_prefetch(&h->sign_models,view->signs[a].model,h->signs[i].root,-1,0,1);
    }
    chars_material_cache_scope(NULL,0);chars_scene_lighting(NULL,NULL);
}
static void grind_sign_snapshot_uv(GrindProps *h,unsigned i,const GrindSignType *t,int advance)
{
#if JGR_GRIND_VIEW_TRIALS
    if(h->freeze_sign_uv){
        h->skipped_uv_steps[h->sign_places[i].type]+=!!advance;
        return; /* Keep this placement's last displayed U/V, including shared tracks. */
    }
#endif
    GrindSignClock *clock=h->sign_clocks+h->sign_places[i].type;
    if(advance)grind_sign_uv_step(clock,t,h->sign_keys+t->first_key);
    h->signs[i].u=clock->u/255.f;h->signs[i].v=clock->v/255.f;
}
void grind_props_draw(const GrindPropsView *view,int pass,int advance)
{
    GrindProps *h=view->props;
    if(!h)return;
    const float *clip=view->clip;
    const float (*planes)[4]=view->planes,(*clip_guard)[4]=view->guard_valid ? view->guard:NULL;
    const ObjectView *medium=view->medium;
    int hide_draws=view->hide_draws;
    if(!pass){
        FPS_PROP_PHASE(FPS_PROP_GRIND_LIGHTS);
#if JGR_FPS_LOGGING
        unsigned before=h->lights.drawn_tris;
#endif
        int hide=hide_draws || savings_probe_hide(SAVINGS_NO_GRIND_LIGHTS);
        int me_lights=(h->me_targets&GRIND_LIGHTS_ON_ME)!=0;
        const GrindLightJob *light_job=me_lights && h->me_bytes ? stage_grind_lights_view(&h->lights):NULL;
        int submit=!hide && (!me_lights || light_job);
        StageObjectBatch light_batch;
        if(submit){
            stage_grind_lights_scope(light_job);
            sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();stage_object_batch_begin(&light_batch,&h->lights);
        }
        for(unsigned i=0;i<GRIND_LIGHTS;i++){
            const GrindLight *l=grind_lights+i;unsigned clock=h->clocks[i];
            /* The original circle controls the simulation clock even on
               a cold frame. A retained visual never feeds back into it. */
            if(!(l->source_flags&8) && !object_circle_visible(medium,l->position[0],l->position[1],l->position[2]))continue;
            if(submit && (!light_job || light_job->admit[i])){
                unsigned offset=0;
                if(light_job)offset=light_job->offset[i];
                else{
                    chars_grind_me_cpu_draw(2);
                    for(unsigned k=0;k<7;k++)if(clock>=l->times[k])offset+=30;
                    if(clock>=l->times[7])offset=0;
                }
                for(unsigned j=0;j<l->count;j++)
                    stage_draw_placed_object(&h->lights,&light_batch,l->first+j,clip,l->texture,offset/256.f);
            }
            if(advance)h->clocks[i]=(clock+1)%l->period;
        }
        if(submit){stage_object_batch_end(&light_batch);stage_grind_lights_scope(NULL);}
#if JGR_FPS_LOGGING
        fps_profile_geometry(FPS_GEOMETRY_LIGHTS,h->lights.drawn_tris-before);
#endif
    }
    FPS_PROP_PHASE(FPS_PROP_GRIND_LIFTS);
    chars_grind_mip_scope(1,h->ad_mips);
    chars_world_frustum(planes);
    for(unsigned i=0;i<2;i++){
        if(view->lifts[i].model==UINT_MAX)continue;
        const CharPose *pose=view->lifts[i].pose;
        unsigned lod=view->lifts[i].model,pose_frame=view->lifts[i].frame;
        h->models.drawn_tris=0;
        if(h->me_targets&GRIND_LIFTS_ON_ME){
            chars_grind_me_draw(GRIND_SIGN_PLACEMENTS+i,&h->models,lod,pass,pose_frame);
        }else{
            chars_grind_me_cpu_draw(1);
            chars_material_instance_scope(h->lift[i].render,pose_frame);
            grind_lift_draw_cached(&h->models,lod,h->lift[i].root,pose,pose_frame,h->lift[i].render,
                                   &h->sign_normal,pass,clip_guard?clip_guard:planes);
        }
#if JGR_FPS_LOGGING
        fps_profile_geometry(lod ? FPS_GEOMETRY_LIFT_FAR:FPS_GEOMETRY_LIFT_NEAR,h->models.drawn_tris);
#endif
#if GRIND_RENDER_PROFILING
        if(h->models.drawn_tris)h->draws++;
#endif
    }
    chars_material_instance_scope(NULL,0);chars_world_frustum(NULL);
    FPS_PROP_PHASE(FPS_PROP_GRIND_SIGNS);
    FPS_RENDER_DETAIL(sign_detail,FPS_RENDER_HOUSE_OTHER);
    /* Hidden signs still advance the original visibility-dependent shared
       UV clocks, once per placement on the opaque pass. */
    if(view->hide_signs){
        if(!pass)for(unsigned a=0;a<view->sign_count;a++) {
            unsigned i=view->signs[a].placement;
            grind_sign_snapshot_uv(h,i,h->sign_types+h->sign_places[i].type,advance);
        }
        chars_grind_mip_scope(0,NULL);
        return;
    }
    chars_scene_lighting(&h->sign_normal,&h->sign_cel);
    chars_material_bounds_scope(&h->sign_models,h->sign_bounds);
    chars_world_frustum(planes);chars_material_fast_scope(1);
#if JGR_FPS_LOGGING
    unsigned triangles_before=h->sign_models.drawn_tris;
#endif
    grind_static_scope(h->sign_static,1);
    grind_static_guard(clip_guard);
    for(unsigned a=0;a<view->sign_count;a++) {
        unsigned i=view->signs[a].placement,model=view->signs[a].model;
        const GrindSignType *t=h->sign_types+h->sign_places[i].type;
        GrindSign *s=h->signs+i;
        if(!pass && t->keys)grind_sign_snapshot_uv(h,i,t,advance);
        if(model==UINT8_MAX)continue;
        if(t->keys)chars_material_uv_offset((int)t->uv_texture,s->u,s->v);
        if(h->me_targets&GRIND_SIGNS_ON_ME){
            chars_grind_me_draw(i,&h->sign_models,model,pass,0);
            if(t->keys)chars_material_uv_offset(-1,0,0);
            continue;
        }
#if JGR_GRIND_PIECE_REUSE
        chars_grind_piece_scope(h->piece_cache,i);
#endif
        chars_grind_me_cpu_draw(0);
        chars_material_instance_scope(s->render,0);
        int cached=!h->sign_static && (t->type==17 || t->type==32);
        chars_material_cache_scope(cached ? s:NULL,1);
        if(cached)chars_material_prefetch(&h->sign_models,model,s->root,-1,0,0);
        if(t->keys){
            uint16_t hidden=view->signs[a].hidden_meshes;
            if(hidden || !grind_static_draw(h->sign_static,&h->sign_models,i,model,s->root,0,pass,planes))
                chars_draw_material_bind_meshes_clipped(&h->sign_models,model,s->root,pass,planes,hidden);
            chars_material_uv_offset(-1,0,0);
        }else{
            unsigned frame=view->signs[a].frame;
            if(!grind_static_draw(h->sign_static,&h->sign_models,i,model,s->root,frame,pass,planes))
                chars_draw_material_pass_clipped(&h->sign_models,model,s->root,0,(float)frame,pass,planes);
        }
    }
#if JGR_GRIND_PIECE_REUSE
    chars_grind_piece_scope(NULL,0);
#endif
    grind_static_scope(h->sign_static,0);
    grind_static_guard(NULL);
    chars_material_instance_scope(NULL,0);
    chars_material_cache_scope(NULL,0);chars_material_fast_scope(0);
    chars_material_bounds_scope(NULL,NULL);
    chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);
    chars_grind_mip_scope(0,NULL);
#if JGR_FPS_LOGGING
    fps_profile_grind_triangles(h->sign_models.drawn_tris-triangles_before);
#endif
}
#if GRIND_RENDER_PROFILING
void grind_props_info(const GrindProps *h,unsigned out[6])
{memset(out,0,6*sizeof *out);if(!h)return;out[0]=h->ticks;out[1]=h->draws;for(unsigned i=0;i<2;i++){out[2+i*2]=h->lift[i].state.phase;out[3+i*2]=h->lift[i].state.frame;}}
#endif

unsigned grind_props_static_bytes(const GrindProps *h)
{return h?grind_static_bytes(h->sign_static):0;}
