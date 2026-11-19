#include "kogane_house.h"
#include "kogane_window_mesh.h"
#include "savings_probe.h"
#include "house_state.h"
#include "player_body.h"
#include "source_body.h"
#include "charpose.h"
#include "audio.h"
#include "fps_render_detail.h"
#include "prop_cadence.h"
#include <stdlib.h>
#include <string.h>
typedef struct {unsigned type,frames,first_box,boxes,sound;} HouseType;
typedef struct {float vertices[24],center[3];} HouseBox;
typedef struct {unsigned address,type,sector;float position[3];int32_t angles[3];} HousePlacement;
#if JGR_PORTABLE_ASSETS
#include "source_data_ptr_kogane_house_data.inc"
#else
#include "generated/source_data/kogane_house_data.inc"
#endif
#define HOUSE_TYPES (sizeof house_types/sizeof *house_types)
#define HOUSE_COUNT (sizeof house_placements/sizeof *house_placements)
typedef struct {
    HouseState state;float root[16],box[2][24],center[2][3],low[3],high[3];
    unsigned sound;int active;
    unsigned render_revision,render_phase;int render_model,render_sector;
    float render_frame,render_mirror;
    PropCadence cadence;
    float draw_root[16];unsigned draw_passes,draw_prepared;
    CharBindBound bind_bound[2];CharBindGeometry *closed_window;
} HouseObject;
struct KoganeHouse {
    Chars models;HouseObject objects[HOUSE_COUNT];float previous[20][3];
    unsigned openings,breaks,contacts,ticks;int previous_valid,sector;
    unsigned draw_epoch,draw_valid,draw_count,alpha_count;
    int needs_window_openings;
    unsigned draw_order[HOUSE_COUNT],alpha_order[HOUSE_COUNT];
    unsigned char model_passes[HOUSE_TYPES*2];unsigned model_passes_valid;
    unsigned visual_refreshed,visual_held,frame_preparations;
    int windows_prepared;
};
static int house_cadence_enabled=1; /* Fixtures can compare full-rate visuals. */
static unsigned house_visual_work[3];
void kogane_house_reset(KoganeHouse *h)
{
    if(!h)return;
    for(unsigned i=0;i<HOUSE_COUNT;i++){
        HouseObject *o=h->objects+i;if(o->sound)audio_world_stop(o->sound);
        o->sound=0;o->active=0;o->state=(HouseState){.mirror=1};o->cadence.valid=0;
    }
    h->previous_valid=0;h->openings=h->breaks=h->contacts=h->ticks=0;
    h->draw_valid=0;
}
static CharLight house_sector_light(int sector)
{
    const float *v=house_lights[sector];
    return (CharLight){{v[3],v[4],v[5]},v[6],v[7],{0xff000000u |
        ((unsigned)(v[0]*255)<<16) | ((unsigned)(v[1]*255)<<8) | (unsigned)(v[2]*255),0},0};
}
static void house_free_windows(KoganeHouse *h)
{
    for(unsigned i=0;i<HOUSE_COUNT;i++) {
        free(h->objects[i].closed_window);
        h->objects[i].closed_window=NULL;
    }
}
void kogane_house_free(KoganeHouse **owner)
{
    if(!owner || !*owner)return;
    kogane_house_reset(*owner);chars_free(&(*owner)->models); /* fences submitted window vertices */
    house_free_windows(*owner);
    free(*owner);*owner=NULL;
}
int kogane_house_load(KoganeHouse **owner)
{
    kogane_house_free(owner);KoganeHouse *h=calloc(1,sizeof *h);if(!h)return -2;
    int error=chars_load(&h->models,"kogane_house.jgc");
    if(!error && (h->models.h->n_chars!=HOUSE_TYPES*2 || h->models.h->n_motions!=HOUSE_TYPES*2))error=-3;
    if(!error)for(unsigned i=0;i<HOUSE_TYPES*2;i++)if(h->models.chars[i].nbones>28 || h->models.chars[i].motion0>=HOUSE_TYPES*2)error=-3;
    if(error){chars_free(&h->models);free(h);return error;}
    for(unsigned i=0;i<HOUSE_TYPES;i++)if(house_types[i].type==18) {
        if(!chars_merge_material_pair(&h->models,i))chars_merge_material_batches(&h->models);
        break;
    }
    for(unsigned i=0;i<HOUSE_COUNT;i++){
        const HousePlacement *p=house_placements+i;const HouseType *t=house_types+p->type;
        HouseObject *o=h->objects+i;float one[3]={1,1,1};
        if(h->models.motions[h->models.chars[p->type*2].motion0].nframes!=t->frames){chars_free(&h->models);free(h);return -3;}
        for(int k=0;k<16;k++)o->root[k]=(k%5)==0;
        source_trs_apply(p->position,p->angles,one,o->root,player_fsca_sin);
        for(unsigned lod=0;lod<2;lod++)
            chars_bind_bound_prepare(&h->models,p->type*2+lod,o->root,o->bind_bound+lod);
        for(int k=0;k<3;k++){o->low[k]=INFINITY;o->high[k]=-INFINITY;}
        for(unsigned b=0;b<t->boxes;b++){
            const HouseBox *box=house_boxes+t->first_box+b;
            source_point(o->root,box->center,o->center[b]);
            for(int v=0;v<8;v++){
                source_point(o->root,box->vertices+v*3,o->box[b]+v*3);
                for(int k=0;k<3;k++){float x=o->box[b][v*3+k];if(x<o->low[k])o->low[k]=x;if(x>o->high[k])o->high[k]=x;}
            }
        }
    }
    chars_material_prefetch_open(&h->models);
    *owner=h;kogane_house_reset(h);return 0;
}
void kogane_house_prepare_windows(KoganeHouse *h)
{
    if(!h || h->windows_prepared)return;
    h->windows_prepared=1;
    void *reserve=malloc(512u*1024u);
    if(!reserve)return;
    /* Use the same post-load reserve as character/audio preloads. A partially
       allocated set has never reached the GE and can be discarded immediately. */
    unsigned count=0;
    for(unsigned i=0;i<HOUSE_COUNT;i++) {
        const HousePlacement *p=house_placements+i;
        if(house_types[p->type].type!=18)continue;
        if(++count>6){house_free_windows(h);break;}
        CharLight light=house_sector_light(p->sector);
        h->objects[i].closed_window=chars_bind_geometry_create(&h->models,p->type*2,h->objects[i].root,&light);
        if(!h->objects[i].closed_window){house_free_windows(h);break;}
    }
    free(reserve);
}
void kogane_house_tick(KoganeHouse *h,const Player *p,const Zones *zones,int sector)
{
    if(!h)return;
    h->ticks++;if(sector>=0 && sector<114)h->sector=sector;
    for(unsigned i=0;i<HOUSE_COUNT;i++){
        const HousePlacement *place=house_placements+i;const HouseType *type=house_types+place->type;
        HouseObject *o=h->objects+i;
        /* 038d24/03901c/039164: original current + neighbouring sectors.
           An omitted transition volume retains the caller's sticky sector. */
        int active=zones && zone_neighbour(zones,sector,(int)place->sector);
        if(!active){
            if(o->active){if(o->sound)audio_world_stop(o->sound);o->sound=0;o->state=(HouseState){.mirror=1};}
            o->active=0;continue;
        }
        o->active=1;
        if(o->sound && audio_world_finished(o->sound)){audio_world_stop(o->sound);o->sound=0;}
        float dx=p->x-place->position[0],dy=p->y-place->position[1],dz=p->z-place->position[2];
        /* R_y(placement yaw) * (1,0,0), as 05a544/04d2d0. */
        float side=o->state.direction[2]*o->root[0]-o->state.direction[0]*o->root[8];
        if(house_state_tick(&o->state,type->type,type->frames,side,(dx*dx+dy*dy)+dz*dz)){
            if(house_is_door(type->type) || type->type==58)h->openings++;else if(type->type==5 || type->type==18)h->breaks++;
            if(type->sound && !o->sound && !p->sound_blocked)o->sound=audio_world_sound((int)type->sound,place->position);
        }
    }
}
void kogane_house_contacts(KoganeHouse *h,const Player *p)
{
    if(!h)return;
    if(p->reset_query || !p->pose_valid){h->previous_valid=0;return;}
    int nearby=0;float reach=player_body_reach(p),pos[3]={p->x,p->y,p->z};
    for(unsigned i=0;i<HOUSE_COUNT;i++){
        HouseObject *o=h->objects+i;if(!o->active || o->state.phase)continue;
        int outside=0;for(int k=0;k<3;k++)if(pos[k]+reach<o->low[k] || pos[k]-reach>o->high[k])outside=1;
        if(!outside)nearby=1;
    }
    if(!nearby){h->previous_valid=0;return;}
    float m[20][16];if(player_body_matrices(p,m)<0){h->previous_valid=0;return;}
    float spheres[20][4];
    for(int b=0;b<20;b++){
        const float *source=PLAYER_BODY[p->pose_model][b].sphere;
        source_point(m[b],source,spheres[b]);spheres[b][3]=source[3];
        if(!h->previous_valid)for(int k=0;k<3;k++)h->previous[b][k]=m[b][k*4+3];
    }
    for(unsigned i=0;i<HOUSE_COUNT;i++){
        HouseObject *o=h->objects+i;const HouseType *type=house_types+house_placements[i].type;
        if(!o->active || o->state.phase)continue;
        float best=INFINITY;
        for(unsigned box=0;box<type->boxes;box++)for(int b=0;b<20;b++){
            if(spheres[b][3]<=0 || !source_body_box_sphere(o->box[box],spheres[b]))continue;
            float origin[3]={m[b][3],m[b][7],m[b][11]},delta[3];
            for(int k=0;k<3;k++)delta[k]=origin[k]-o->center[box][k];
            float distance=sqrtf(probe_fipr(delta,delta));
            if(distance<best){
                best=distance;o->state.contact=1;h->contacts++;
                for(int k=0;k<3;k++)o->state.direction[k]=origin[k]-h->previous[b][k];
            }
        }
    }
    for(int b=0;b<20;b++)for(int k=0;k<3;k++)h->previous[b][k]=m[b][k*4+3];
    h->previous_valid=1;
}
static void house_render_revision(HouseObject *o,int model,int sector)
{
    if(!o->render_revision || o->render_model!=model || o->render_sector!=sector ||
       o->render_phase!=o->state.phase || o->render_frame!=o->state.frame || o->render_mirror!=o->state.mirror) {
        o->render_revision++;o->render_model=model;o->render_sector=sector;
        o->render_phase=o->state.phase;o->render_frame=o->state.frame;o->render_mirror=o->state.mirror;
    }
}
static CharLight house_render_light(const KoganeHouse *h)
{return house_sector_light(h->sector);}
static unsigned house_draw_order(const KoganeHouse *h,const float eye[3],const float forward[3],
                                 const ObjectView *small,const ObjectView *medium,int pass,unsigned order[HOUSE_COUNT])
{
    unsigned count=0;float depths[HOUSE_COUNT];
    for(unsigned i=0;i<HOUSE_COUNT;i++)if(h->objects[i].active){
        const float *p=house_placements[i].position;
        /* 058428/05c970 use the small circle; 04d488/05a730/0eaa2c
           use the current sector's medium circle. All use 0c32cc. */
        unsigned type=house_types[house_placements[i].type].type;
        const ObjectView *view=type==4 || type==58 ? small:medium;
        if(!object_pickup_visible(view,p[0],p[1],p[2]))continue;
        float depth=(p[0]-eye[0])*forward[0]+(p[1]-eye[1])*forward[1]+(p[2]-eye[2])*forward[2];
        unsigned at=count++;
        /* PVR translucent strips follow opaque geometry. PSP needs an
           explicit far-to-near order for the separate door assemblies. */
        if(pass==1)while(at && depths[at-1]<depth){order[at]=order[at-1];depths[at]=depths[at-1];at--;}
        order[at]=i;depths[at]=depth;
    }
    return count;
}
static void house_prepare_draw(KoganeHouse *h,const float eye[3],const float forward[3],const float planes[6][4],
                                const ObjectView *small,const ObjectView *medium)
{
    unsigned epoch=chars_frame_serial();
    if(h->draw_valid && h->draw_epoch==epoch)return;
    h->draw_valid=1;h->draw_epoch=epoch;h->frame_preparations++;house_visual_work[2]++;
    h->draw_count=h->alpha_count=0;h->needs_window_openings=0;
    if(!h->model_passes_valid) {
        for(unsigned ci=0;ci<HOUSE_TYPES*2;ci++)h->model_passes[ci]=
            chars_material_pass_present(&h->models,ci,0) | (chars_material_pass_present(&h->models,ci,1)<<1);
        h->model_passes_valid=1;
    }
    unsigned order[HOUSE_COUNT],count=house_draw_order(h,eye,forward,small,medium,0,order);
    float alpha_depth[HOUSE_COUNT];
    for(unsigned draw=0;draw<count;draw++) {
        unsigned i=order[draw];HouseObject *o=h->objects+i;const HousePlacement *p=house_placements+i;
        if(house_types[p->type].type==18 && p->sector==86)h->needs_window_openings=1;
        float dx=eye[0]-p->position[0],dy=eye[1]-p->position[1],dz=eye[2]-p->position[2];
        int ci=p->type*2+((dx*dx+dy*dy)+dz*dz>=savings_probe_lod2(house_lod_distance2));
        unsigned passes=h->model_passes[ci];if(!passes)continue;
        int force=!o->render_revision || o->render_model!=ci || o->render_sector!=h->sector ||
            o->render_phase!=o->state.phase || o->render_mirror!=o->state.mirror;
        if(prop_cadence_refresh(&o->cadence,epoch,i,force,house_cadence_enabled)) {
            unsigned previous=o->render_revision;house_render_revision(o,ci,h->sector);
            h->visual_refreshed+=previous!=o->render_revision;house_visual_work[0]+=previous!=o->render_revision;
        } else if(o->render_frame!=o->state.frame){h->visual_held++;house_visual_work[1]++;}
        /* The camera and LOD remain current even on a held animation frame.
           Both draw passes must use the same selected snapshot and bounds. */
        if(!o->render_phase && o->render_mirror==1.f)for(unsigned pass=0;pass<2;pass++)
            if((passes&(1u<<pass)) && !chars_bind_bound_visible(o->bind_bound+(ci&1),planes,pass))passes&=~(1u<<pass);
        if(!passes)continue;
        memcpy(o->draw_root,o->root,sizeof o->draw_root);
        for(unsigned k=0;k<3;k++)o->draw_root[k*4+2]*=o->render_mirror;
        o->draw_passes=passes;o->draw_prepared=0;h->draw_order[h->draw_count++]=i;
        if(passes&2) {
            float depth=-(dx*forward[0]+dy*forward[1]+dz*forward[2]);unsigned at=h->alpha_count++;
            while(at && alpha_depth[at-1]<depth){h->alpha_order[at]=h->alpha_order[at-1];alpha_depth[at]=alpha_depth[at-1];at--;}
            h->alpha_order[at]=i;alpha_depth[at]=depth;
        }
    }
}
int kogane_house_needs_window_openings(KoganeHouse *h,const float eye[3],const float forward[3],const float planes[6][4],
                                      const ObjectView *small,const ObjectView *medium)
{
    if(!h || savings_probe_hide(SAVINGS_NO_HOUSES))return 0;
    house_prepare_draw(h,eye,forward,planes,small,medium);
    return h->needs_window_openings;
}
static const CharBindGeometry *house_closed_window(const HouseObject *o,const CharLight *light)
{
    return !o->render_phase && !(o->render_model&1) && o->render_mirror==1.f &&
        chars_bind_geometry_matches(o->closed_window,light) ? o->closed_window:NULL;
}
void kogane_house_prefetch(KoganeHouse *h,const float eye[3],const float forward[3],const float planes[6][4],
                           const ObjectView *small,const ObjectView *medium)
{
    if(!h || savings_probe_hide(SAVINGS_NO_HOUSES))return;
    FPS_RENDER_DETAIL(house_detail,FPS_RENDER_HOUSE_OTHER);
    house_prepare_draw(h,eye,forward,planes,small,medium);
    CharLight light=house_render_light(h);chars_scene_lighting(&light,NULL);
    for(unsigned draw=0;draw<h->draw_count;draw++) {
        HouseObject *o=h->objects+h->draw_order[draw];
        if(house_closed_window(o,&light)){o->draw_prepared=1;continue;}
        chars_material_cache_scope(o,o->render_revision);
        {FPS_RENDER_DETAIL(cache_detail,FPS_RENDER_HOUSE_CACHE);
         o->draw_prepared=chars_material_prefetch(&h->models,o->render_model,o->draw_root,
            o->render_phase ? 0:-1,o->render_frame,1);}
    }
    chars_material_cache_scope(NULL,0);chars_scene_lighting(NULL,NULL);
}
void kogane_house_draw(KoganeHouse *h,const float eye[3],const float forward[3],const float planes[6][4],
                       const ObjectView *small,const ObjectView *medium,int pass)
{
    if(!h || (unsigned)pass>1 || savings_probe_hide(SAVINGS_NO_HOUSES))return;
    FPS_RENDER_DETAIL(house_detail,FPS_RENDER_HOUSE_OTHER);
    house_prepare_draw(h,eye,forward,planes,small,medium);
    unsigned count=pass ? h->alpha_count:h->draw_count;const unsigned *order=pass ? h->alpha_order:h->draw_order;
    if(!count)return;
    /* 039bxx -> 0c39e0: original per-sector normal light. Imported
       source normals must be shaded here, not left at full white. */
    CharLight light=house_render_light(h);
    chars_scene_lighting(&light,NULL);
    chars_world_frustum(planes);
    chars_material_fast_scope(1);
    for(unsigned draw=0;draw<count;draw++){
        unsigned i=order[draw];
        const HousePlacement *p=house_placements+i;HouseObject *o=h->objects+i;int ci=o->render_model;
        if(!(o->draw_passes&(1u<<pass)))continue;
        chars_material_cache_scope(o,o->render_revision);
        const CharBindGeometry *closed=house_closed_window(o,&light);
        chars_bind_geometry_scope(closed);
        if(!closed && !o->draw_prepared){FPS_RENDER_DETAIL(cache_detail,FPS_RENDER_HOUSE_CACHE);
            o->draw_prepared=chars_material_prefetch(&h->models,ci,o->draw_root,o->render_phase ? 0:-1,o->render_frame,0);}
        chars_material_depth_sort(house_is_door(house_types[p->type].type) ? forward:NULL);
        /* Closed objects use the bind hierarchy; animated fragments retain
           their original per-node scale keys, including the final zeros. */
        if(o->render_phase)chars_draw_material_pass_clipped(&h->models,ci,o->draw_root,0,o->render_frame,pass,planes);
        else chars_draw_material_bind_clipped(&h->models,ci,o->draw_root,pass,planes);
    }
    chars_material_cache_scope(NULL,0);
    chars_bind_geometry_scope(NULL);
    chars_material_fast_scope(0);
    chars_material_depth_sort(NULL);chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);
}
void kogane_house_info(const KoganeHouse *h,unsigned out[4])
{out[0]=h?h->openings:0;out[1]=h?h->breaks:0;out[2]=h?h->contacts:0;out[3]=h?h->ticks:0;}
void kogane_house_visual_totals(unsigned out[3])
{memcpy(out,house_visual_work,sizeof house_visual_work);}
