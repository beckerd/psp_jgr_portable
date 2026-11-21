#include "grind_props.h"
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
#endif
#include <pspgu.h>
#include <pspgum.h>
#include <stdlib.h>
#include <string.h>
typedef struct {float pos[3];int32_t ang[3];float scale[3];} GrindPlacement;
typedef struct {float vertices[9];unsigned bone,surface,mask,flags;} GrindTriangle;
typedef struct {unsigned first,count,texture,period,times[8];float position[3];unsigned source_flags;} GrindLight;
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
    CharMaterialInstance *render;
} GrindLift;
typedef struct {float root[16],u,v;CharMaterialInstance *render;unsigned born;} GrindSign;
struct GrindProps {
    Chars models,sign_models;Stage lights;Collision *collision;GrindLift lift[2];unsigned clocks[GRIND_LIGHTS],ticks,draws;
    GrindSignType sign_types[GRIND_SIGN_TYPES];GrindSignPlacement sign_places[GRIND_SIGN_PLACEMENTS];
    GrindSign signs[GRIND_SIGN_PLACEMENTS];GrindSignClock sign_clocks[GRIND_SIGN_TYPES];GrindSignKey *sign_keys;
    CharLight sign_normal,sign_cel;unsigned sign_worker_attempted;
    CharMaterialBounds *sign_bounds;GrindStatic *sign_static;
    uint32_t sign_active;unsigned char sign_list[GRIND_SIGN_PLACEMENTS],sign_count;int sign_sector;
#if JGR_GRIND_PROBE
    unsigned held_sign_ticks,hold_sign_active;
    CharPose held_lift_pose[2][6];unsigned held_lift_frame[2],held_lift_valid;
#endif
};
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
                        grind_channel_constant(sample.keys,channel->off_scl,channel->nscl,12);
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
/* Reflected trim is optional decoration: omit it from all sign assemblies,
   retaining ordinary textured surfaces and all original UV clocks. Apply before the
   prepared-bank binding so an older cache cannot restore removed layers. */
static unsigned grind_signs_simple_displays(GrindProps *h)
{
    Chars *c=&h->sign_models;unsigned removed=0;
    for(unsigned i=0;i<GRIND_SIGN_TYPES;i++) {
        const GrindSignType *t=h->sign_types+i;
        for(unsigned lod=0;lod<(t->near_model==t->far_model?1u:2u);lod++) {
            const JgcChar *ch=c->chars+(lod?t->far_model:t->near_model);
            for(unsigned k=0;k<ch->nbones;k++) {
                JgcBone *bone=c->bones+ch->bone0+k;unsigned kept=0;
                for(unsigned b=0;b<bone->nbatch;b++) {
                    JgcBatch *batch=c->batch+bone->batch0+b;
                    if(batch->flags&2048){removed+=batch->n_idx/3;continue;}
                    c->batch[bone->batch0+kept++]=*batch;
                }
                bone->nbatch=kept;
            }
        }
    }
    if(removed) {
        /* Keep the directory dense for ordinary material batching too.
           Vertex/index offsets stay unchanged; no mesh data is copied. */
        unsigned at=0;
        for(unsigned k=0;k<c->h->n_bones;k++) {
            JgcBone *bone=c->bones+k;unsigned first=bone->batch0;bone->batch0=at;
            for(unsigned b=0;b<bone->nbatch;b++)c->batch[at++]=c->batch[first+b];
        }
        c->h->n_batches=at;
    }
    return removed;
}
static int grind_signs_load(GrindProps *h)
{
    GrindSignHeader head;GrindSignLight light;int result=-3;FILE *f=fopen("grind_signs.bin","rb");if(!f)return -1;
    if(fread(&head,1,sizeof head,f)!=sizeof head || memcmp(head.magic,"GSN1",4) || head.version!=GRIND_SIGN_VERSION ||
       head.types!=GRIND_SIGN_TYPES || head.placements!=GRIND_SIGN_PLACEMENTS || head.models!=GRIND_SIGN_MODELS ||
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
    unsigned simplified=grind_signs_simple_displays(h);
    printf("GRIND_SIGN_SIMPLIFY reflection_triangles_removed=%u ticker_clocks_preserved=1\n",simplified);
    printf("GRIND_SIGNS placements=%u types=%u models=%u textures=%u vertices=%u keys=%u\n",
        (unsigned)head.placements,(unsigned)head.types,(unsigned)head.models,(unsigned)head.textures,h->sign_models.h->n_verts,(unsigned)head.keys);
    result=0;
done:fclose(f);return result;
}
static unsigned grind_signs_binding(const GrindProps *h)
{
    unsigned hash=grind_static_source_hash(&h->sign_models,2166136261u);
    hash=grind_static_hash(hash,h->sign_types,sizeof h->sign_types);
    hash=grind_static_hash(hash,&h->sign_normal,sizeof h->sign_normal);
    hash=grind_static_hash(hash,&h->sign_cel,sizeof h->sign_cel);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)hash=grind_static_hash(hash,h->signs[i].root,sizeof h->signs[i].root);
    return hash;
}
static void grind_sign_retire(GrindProps *h,unsigned i)
{
    grind_static_retire(h->sign_static,&h->sign_models,i);
    chars_material_prefetch_retire(&h->sign_models,h->signs+i);
}
void grind_props_sector(GrindProps *h,const Zones *zones,int sector)
{
    /* 0f5798 / 0c2cf8: current sector plus authored neighbours. An invalid
       volume result retains the last sector, just as 0c24a8 does. No bounds,
       matrices, allocation or worker waits on this transition-only path. */
    if(!h || !zones || sector<0 || sector>=zones->nzones || sector>=GRIND_SIGN_SECTORS || sector==h->sign_sector)return;
    unsigned char admitted[GRIND_SIGN_SECTORS]={0};admitted[sector]=1;
    for(int n=0;n<zones->nnb[sector];n++) {
        unsigned z=zones->nb[sector][n];if(z<GRIND_SIGN_SECTORS)admitted[z]=1;
    }
    uint32_t active=0;h->sign_count=0;
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++) {
        uint32_t bit=1u<<i;
        if(admitted[h->sign_places[i].sector]) {
            active|=bit;h->sign_list[h->sign_count++]=i;
            /* 0fc5a4 initializes frame zero; 0fc6b8's first update only
               enters state 1. Common members retain their own motion age. */
            if(!(h->sign_active&bit))h->signs[i].born=h->ticks+1;
        }else if(h->sign_active&bit)grind_sign_retire(h,i);
    }
    /* Stable authored order preserves transparent submission and the order
       of per-placement advances of each shared UV track. Neither retiring
       nor creating a sign resets those descriptors (0ff434 / 0ff5fc). */
    h->sign_active=active;h->sign_sector=sector;
}
void grind_props_reset(GrindProps *h)
{
    if(!h)return;
    for(unsigned i=0;i<2;i++){
        GrindLift *o=h->lift+i;if(o->handle)col_surface_remove(h->collision,o->handle);
        for(unsigned k=0;k<4;k++){if(o->sound[k])audio_world_stop(o->sound[k]);o->sound[k]=0;}
        memset(&o->state,0,sizeof o->state);o->handle=o->valid=o->buffer=0;
        o->pose_frame=o->geometry_frame=~0u;o->settled=0;
    }
    memset(h->clocks,0,sizeof h->clocks);h->ticks=h->draws=0;
    memset(h->sign_clocks,0,sizeof h->sign_clocks);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        if(h->sign_active&(1u<<i))grind_sign_retire(h,i);
        h->signs[i].u=h->signs[i].v=0;h->signs[i].born=1;
    }
    h->sign_active=h->sign_count=0;h->sign_sector=-1;
#if JGR_GRIND_PROBE
    h->hold_sign_active=h->held_sign_ticks=h->held_lift_valid=0;
#endif
}
void grind_props_free(GrindProps **owner)
{if(owner && *owner){GrindProps *h=*owner;unsigned work[2][4]={{0}};
    chars_material_instance_scope(NULL,0);
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS+2;i++){
        unsigned lift=i>=GRIND_SIGN_PLACEMENTS;unsigned w[4];
        CharMaterialInstance *p=lift?h->lift[i-GRIND_SIGN_PLACEMENTS].render:h->signs[i].render;
        chars_material_instance_work(p,w);for(unsigned k=0;k<4;k++)work[lift][k]+=w[k];chars_material_instance_free(p);
    }
    printf("GRIND_PREPARATION signs_build=%u signs_reuse=%u signs_visibility_reuse=%u signs_guard_reuse=%u lifts_build=%u lifts_reuse=%u lifts_visibility_reuse=%u lifts_guard_reuse=%u\n",
        work[0][0],work[0][1],work[0][2],work[0][3],work[1][0],work[1][1],work[1][2],work[1][3]);
    grind_props_reset(h);chars_free(&h->models);chars_free(&h->sign_models);grind_static_free(h->sign_static);free(h->sign_bounds);free(h->sign_keys);stage_free(&h->lights);free(h);*owner=NULL;}}
int grind_props_load(GrindProps **owner,Collision *collision)
{
    grind_props_free(owner);GrindProps *h=calloc(1,sizeof *h);if(!h)return -2;h->collision=collision;
    int error=chars_load(&h->models,"grind_lifts.jgc");
    if(!error && (h->models.h->n_chars!=2 || h->models.chars[0].nbones!=6 || h->models.chars[1].nbones!=6 || h->models.motions[0].nframes!=226))error=-3;
    if(!error){error=stage_load(&h->lights,"grind_lights.jgs");}
    if(!error)error=chars_load_sections(&h->sign_models,"grind_signs.jgc");
    if(!error && h->sign_models.h->n_chars!=GRIND_SIGN_MODELS)error=-3;
    if(!error)error=grind_signs_load(h);
    if(error){grind_props_free(&h);return error;}
    grind_signs_restore_light_rgb(h);
    if(h->sign_models.vertex_data)h->sign_static=grind_static_load(&h->sign_models,"data/cache/grind_signs.gsp",grind_signs_binding(h));
    unsigned lit=0,merged=0;
    if(!h->sign_static){
        /* Missing/stale optional preparation stays playable without live
           light or reflection work. The computer-prepared bank supplies
           the intended colors; fallback uses the asset's base colors. */
        for(unsigned b=0;b<h->sign_models.h->n_batches;b++)h->sign_models.batch[b].flags|=8;
        merged=chars_merge_material_ordered(&h->sign_models);
        printf("GRIND_STATIC unlit_fallback=1 prepared_bank_required_for_colors=1\n");
    }
    if(!h->sign_static){
        h->sign_bounds=chars_material_bounds_create(&h->sign_models);
        for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
            const GrindSignType *t=h->sign_types+h->sign_places[i].type;
            unsigned a=h->sign_models.chars[t->near_model].nbones,b=h->sign_models.chars[t->far_model].nbones;
            h->signs[i].render=chars_material_instance_create(a>b?a:b);
        }
    }
    for(unsigned i=0;i<2;i++)h->lift[i].render=chars_material_instance_create(6);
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
    if(t->near_model==t->far_model)return t->near_model;
    float dx=eye[0]-p->pos[0],dy=eye[1]-p->pos[1],dz=eye[2]-p->pos[2];
    /* 0fc7c4 distance for animated signs; the PSP also uses the original
       far trees for UV types 12/17/32. UV clocks remain shared across LODs. */
    return (dx*dx+dy*dy)+dz*dz>=62500.f ? t->far_model:t->near_model;
}
static unsigned grind_sign_draw_model(const GrindProps *h,const GrindSignType *t,const GrindSignPlacement *p,const float eye[3])
{
#if JGR_GRIND_LOD_TRIALS
    float threshold=savings_probe_sign_lod2(62500.f);
    if(threshold!=62500.f && t->near_model!=t->far_model) {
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
    if(hold && !h->hold_sign_active)h->held_sign_ticks=h->ticks;
    h->hold_sign_active=hold;
    return hold ? h->held_sign_ticks:h->ticks;
#else
    return h->ticks;
#endif
}
static unsigned grind_sign_frame(const GrindSign *s,unsigned ticks,unsigned frames)
{
    int32_t age=(int32_t)(ticks-s->born);
    return frames && age>0 ? (unsigned)age%frames:0;
}
void grind_props_early_prefetch(GrindProps *h,const float eye[3],const float planes[6][4])
{
    if(!h || !h->sign_static)return;
    GRIND_SCOPE(queue_scope,GRIND_SIGN_QUEUE);
    grind_static_poll(&h->sign_models);
    if(savings_probe_hide(SAVINGS_NO_GRIND_SIGNS) || savings_probe_hide(SAVINGS_SIGN_CPU))return;
    unsigned tick=grind_sign_ticks(h),best[2]={~0u,~0u},cost[2]={0,0},models[2]={0,0},frames[2]={0,0};
    /* Spend the bounded two-job pool on the largest visible moving pieces.
       The renderer still applies the original object-circle gates. */
    for(unsigned a=0;a<h->sign_count;a++) {unsigned i=h->sign_list[a];
        const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
        if(t->keys || !savings_probe_sign_draw(t->type))continue;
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
void grind_props_prefetch(GrindProps *h,const float eye[3],const ObjectView *medium)
{
    if(!h || savings_probe_hide(SAVINGS_NO_GRIND_SIGNS))return;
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
    for(unsigned a=0;a<h->sign_count;a++) {unsigned i=h->sign_list[a];
        const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
        if(!savings_probe_sign_draw(t->type))continue;
        if((t->type!=17 && t->type!=32) || !object_circle_visible(medium,p->pos[0],p->pos[1],p->pos[2]))continue;
        if(!h->sign_worker_attempted){h->sign_worker_attempted=1;chars_material_prefetch_open(&h->sign_models);}
        chars_material_cache_scope(h->signs+i,1);
        chars_material_prefetch(&h->sign_models,grind_sign_draw_model(h,t,p,eye),h->signs[i].root,-1,0,1);
    }
    chars_material_cache_scope(NULL,0);chars_scene_lighting(NULL,NULL);
}
void grind_props_draw(GrindProps *h,const float eye[3],const float planes[6][4],const float clip[16],
                      const ObjectView *medium,const ObjectView *large,int pass,int advance)
{
    if(!h)return;
    int hide_draws=view_mode_hides(view_probe_mode(),VIEW_NO_SPECIAL_SCENERY);
    /* Same conservative +/-6 NDC guard used by city geometry: its maximum
       screen X is 3488, within the GE's 0..4096 coordinate range. */
    float guard[6][4];const float (*clip_guard)[4]=NULL;
    if(JGR_GRIND_GUARD && clip && planes){
        int valid=1;
        for(unsigned p=0;p<6;p++){
            float n=0,scale=p<4?1.f/6.f:1.f,sign=p&1?-1.f:1.f;
            for(unsigned k=0;k<4;k++){guard[p][k]=clip[12+k]+sign*scale*clip[p/2*4+k];if(k<3)n+=guard[p][k]*guard[p][k];}
            n=sqrtf(n);if(!(n>0) || !isfinite(n)){valid=0;break;}
            for(unsigned k=0;k<4;k++){guard[p][k]/=n;if(!isfinite(guard[p][k]))valid=0;}
        }
        if(valid)clip_guard=guard;
    }
    unsigned sign_ticks=grind_sign_ticks(h);
#if JGR_GRIND_PROBE
    if(!pass && !savings_probe_hide(SAVINGS_HOLD_LIFTS))h->held_lift_valid=0;
#endif
    if(!pass){
        FPS_PROP_PHASE(FPS_PROP_GRIND_LIGHTS);
#if JGR_FPS_LOGGING
        unsigned before=h->lights.drawn_tris;
#endif
        int hide=hide_draws || savings_probe_hide(SAVINGS_NO_GRIND_LIGHTS);
        StageObjectBatch light_batch;
        if(!hide){sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();stage_object_batch_begin(&light_batch,&h->lights);}
        for(unsigned i=0;i<GRIND_LIGHTS;i++){
            const GrindLight *l=grind_lights+i;unsigned clock=h->clocks[i],offset=0;
            /* 0ff5fc returns before 0c45d8 (including its UV clock) when
               outside 0c3498. Flags 8 bypasses this for types 0..9. */
            if(!(l->source_flags&8) && !object_circle_visible(medium,l->position[0],l->position[1],l->position[2]))continue;
            for(unsigned k=0;k<7;k++)if(clock>=l->times[k])offset+=30;
            if(clock>=l->times[7])offset=0;
            if(!hide)for(unsigned j=0;j<l->count;j++)stage_draw_placed_object(&h->lights,&light_batch,l->first+j,clip,l->texture,offset/256.f);
            if(advance)h->clocks[i]=(clock+1)%l->period;
        }
        if(!hide)stage_object_batch_end(&light_batch);
#if JGR_FPS_LOGGING
        fps_profile_geometry(FPS_GEOMETRY_LIGHTS,h->lights.drawn_tris-before);
#endif
    }
    FPS_PROP_PHASE(FPS_PROP_GRIND_LIFTS);
    chars_world_frustum(planes);
    for(unsigned i=0;i<2;i++){
        if(hide_draws || savings_probe_hide(SAVINGS_NO_GRIND_LIFTS))break;
        const float *p=grind_placements[i].pos;float dx=eye[0]-p[0],dy=eye[1]-p[1],dz=eye[2]-p[2];
        /* 0f8724's medium-circle gate precedes its 500-unit LOD test. */
        if(!object_circle_visible(medium,p[0],p[1],p[2]))continue;
        unsigned lod=((dx*dx+dy*dy)+dz*dz)>=250000.f;
        if(!chars_actor_visible(&h->models,(int)lod,h->lift[i].root))continue;
        grind_lift_pose(h,h->lift+i);
        const CharPose *pose=h->lift[i].pose;unsigned pose_frame=h->lift[i].pose_frame;
#if JGR_GRIND_PROBE
        if(savings_probe_hide(SAVINGS_HOLD_LIFTS)) {
            if(!(h->held_lift_valid&(1u<<i))){memcpy(h->held_lift_pose[i],pose,sizeof h->held_lift_pose[i]);h->held_lift_frame[i]=pose_frame;h->held_lift_valid|=1u<<i;}
            pose=h->held_lift_pose[i];pose_frame=h->held_lift_frame[i];
        }
#endif
        chars_material_instance_scope(h->lift[i].render,pose_frame);
        h->models.drawn_tris=0;grind_lift_draw_cached(&h->models,lod,h->lift[i].root,pose,pose_frame,h->lift[i].render,pass,clip_guard?clip_guard:planes);
#if JGR_FPS_LOGGING
        fps_profile_geometry(lod ? FPS_GEOMETRY_LIFT_FAR:FPS_GEOMETRY_LIFT_NEAR,h->models.drawn_tris);
#endif
        if(h->models.drawn_tris)h->draws++;
    }
    chars_material_instance_scope(NULL,0);chars_world_frustum(NULL);
    FPS_PROP_PHASE(FPS_PROP_GRIND_SIGNS);
    FPS_RENDER_DETAIL(sign_detail,FPS_RENDER_HOUSE_OTHER);
    /* Hidden signs still advance the original visibility-dependent shared
       UV clocks, once per placement on the opaque pass. */
    if(hide_draws || savings_probe_hide(SAVINGS_NO_GRIND_SIGNS)){
        if(!pass)for(unsigned a=0;a<h->sign_count;a++){unsigned i=h->sign_list[a];
            const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;
            if(!t->keys || !object_circle_visible(medium,p->pos[0],p->pos[1],p->pos[2]))continue;
            GrindSignClock *clock=h->sign_clocks+p->type;
            if(advance)grind_sign_uv_step(clock,t,h->sign_keys+t->first_key);
            h->signs[i].u=clock->u/255.f;h->signs[i].v=clock->v/255.f;
        }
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
    for(unsigned a=0;a<h->sign_count;a++){unsigned i=h->sign_list[a];
        const GrindSignPlacement *p=h->sign_places+i;const GrindSignType *t=h->sign_types+p->type;GrindSign *s=h->signs+i;
        if(!object_circle_visible(t->keys?medium:large,p->pos[0],p->pos[1],p->pos[2]))continue;
        /* Selected hidden types keep exactly the same shared UV clock
           advancement and born/sector state as visible types. */
        if(!savings_probe_sign_draw(t->type)) {
            if(t->keys && !pass) {
                GrindSignClock *clock=h->sign_clocks+p->type;
                if(advance)grind_sign_uv_step(clock,t,h->sign_keys+t->first_key);
                s->u=clock->u/255.f;s->v=clock->v/255.f;
            }
            continue;
        }
        unsigned model=grind_sign_draw_model(h,t,p,eye);
        chars_material_instance_scope(s->render,0);
        int cached=!h->sign_static && (t->type==17 || t->type==32);
        chars_material_cache_scope(cached ? s:NULL,1);
        if(cached)chars_material_prefetch(&h->sign_models,model,s->root,-1,0,0);
        if(t->keys){
            if(!pass){
                GrindSignClock *clock=h->sign_clocks+p->type;
                if(advance)grind_sign_uv_step(clock,t,h->sign_keys+t->first_key);
                s->u=clock->u/255.f;s->v=clock->v/255.f;
            }
            chars_material_uv_offset((int)t->uv_texture,s->u,s->v);
            if(!grind_static_draw(h->sign_static,&h->sign_models,i,model,s->root,0,pass,planes))
                chars_draw_material_bind_clipped(&h->sign_models,model,s->root,pass,planes);
            chars_material_uv_offset(-1,0,0);
        }else{
            const JgcChar *ch=h->sign_models.chars+model;unsigned frames=h->sign_models.motions[ch->motion0].nframes;
            unsigned frame=grind_sign_frame(s,sign_ticks,frames);
            if(!grind_static_draw(h->sign_static,&h->sign_models,i,model,s->root,frame,pass,planes))
                chars_draw_material_pass_clipped(&h->sign_models,model,s->root,0,(float)frame,pass,planes);
        }
    }
    grind_static_scope(h->sign_static,0);
    grind_static_guard(NULL);
    chars_material_instance_scope(NULL,0);
    chars_material_cache_scope(NULL,0);chars_material_fast_scope(0);
    chars_material_bounds_scope(NULL,NULL);
    chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);
#if JGR_FPS_LOGGING
    fps_profile_grind_triangles(h->sign_models.drawn_tris-triangles_before);
#endif
}
void grind_props_info(const GrindProps *h,unsigned out[6])
{memset(out,0,6*sizeof *out);if(!h)return;out[0]=h->ticks;out[1]=h->draws;for(unsigned i=0;i<2;i++){out[2+i*2]=h->lift[i].state.phase;out[3+i*2]=h->lift[i].state.frame;}}

unsigned grind_props_static_bytes(const GrindProps *h)
{return h?grind_static_bytes(h->sign_static):0;}
