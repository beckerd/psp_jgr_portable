/* Observe the sampler at the GU draw, including two owners sharing the
   same texture slot. Every mode must submit the same vertices and passes. */
static void observe_texture_draw(const void *indices,const void *vertices,int count);
#define JGR_TEST_DRAW_OBSERVER(p,f,n,i,v) observe_texture_draw(i,v,n)
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

enum { BATCHES=12 };
typedef struct {
    unsigned sampled,alpha_test,blended,depth_mask,cull;
    int dst;
    JgsVert vertices[3];
} Draw;
static Draw emitted[BATCHES],baseline[BATCHES];
static unsigned seen,order[BATCHES],baseline_order[BATCHES],draw_count;
static unsigned triangles[FPS_GEOMETRY_GROUPS];
void fps_profile_geometry(unsigned group,unsigned n){triangles[group]+=n;}
static void observe_texture_draw(const void *indices,const void *vertices,int count)
{
    const unsigned short *ix=indices;const JgsVert *v=vertices;
    for(int i=0;i<count;i+=3){
        unsigned id=v[ix ? ix[i] : i].color&255u;
        assert(id<BATCHES && !(seen&(1u<<id)));seen|=1u<<id;order[draw_count++]=id;
        Draw *d=emitted+id;
        d->sampled=gu.enabled[GU_TEXTURE_2D];d->alpha_test=gu.enabled[GU_ALPHA_TEST];
        d->blended=gu.enabled[GU_BLEND];d->depth_mask=gu.depthmask;d->cull=gu.enabled[GU_CULL_FACE];d->dst=gu.dst;
        for(unsigned j=0;j<3;j++)d->vertices[j]=v[ix ? ix[i+j]:i+j];
    }
}

int main(void)
{
    const unsigned slot[]={21,39,21,21,39,52,39,21,39,21,39,52};
    /* 0/1 are near building, 2 is near item, 3..8 are far building
       (7/8 instanced), and 9..11 far items. 6 was authored untextured. */
    const unsigned building=3u|(63u<<3),far_building=63u<<3,originally_flat=1u<<6;
    const unsigned alpha=(1u<<1)|(1u<<4)|(1u<<6)|(1u<<8)|(1u<<10);
    const unsigned selected39=(1u<<4)|(1u<<8);
    const unsigned modes[]={GRIND_TOUR_NORMAL,GRIND_TOUR_FLAT_BUILDINGS,GRIND_TOUR_FLAT_FAR_BUILDINGS,
        GRIND_TOUR_FLAT_FAR_OPAQUE,GRIND_TOUR_FLAT_FAR_ALPHA,GRIND_TOUR_FLAT_FAR_TEXTURE_BASE+39,
        GRIND_TOUR_FLAT_FAR_TEXTURE_BASE+13,GRIND_TOUR_NORMAL};
    const unsigned flat[]={0,building,far_building,far_building&~alpha,far_building&alpha,selected39,0,0};
    unsigned char pixels[2048]={0};JgsTex textures[53];
    for(unsigned i=0;i<53;i++)textures[i]=(JgsTex){.w=32,.h=32,.off_pix=1024};
    JgsHeader h={.n_obj=5,.n_batch=BATCHES,.n_vert=3*BATCHES,.n_idx=3,.n_tex=53};
    JgsObj objects[]={{.r=.5f,.n_batch=2,.pad=1},{.r=.5f,.first_batch=2,.n_batch=1,.pad=2},
        {.r=.5f,.first_batch=3,.n_batch=4,.flags=JGS_O_FAR,.pad=3},
        {.r=.5f,.first_batch=7,.n_batch=2,.flags=JGS_O_FAR|JGS_O_INSTANCE,.pad=3},
        {.r=.5f,.first_batch=9,.n_batch=3,.flags=JGS_O_FAR,.pad=4}};
    unsigned short indices[]={0,1,2},instances[]={0,0,0,1,0};
    StageInstance instance={.matrix={1,0,0,0,0,1,0,0,0,0,1,0},.bound={.r=.5f}};
    JgsBatch batches[BATCHES];JgsVert vertices[BATCHES*3]={0};
    for(unsigned i=0;i<BATCHES;i++){
        batches[i]=(JgsBatch){.n_vert=3,.n_idx=3,.vert_off=i*3,.tex=slot[i],
            .flags=((alpha>>i)&1 ? JGS_B_ALPHA:0)|(i==6 ? JGS_B_NOTEX:0)};
        vertices[3*i]=(JgsVert){.color=0xff000000u+i,.x=-.25f,.y=-.25f};
        vertices[3*i+1]=vertices[3*i];vertices[3*i+1].x=.25f;
        vertices[3*i+2]=vertices[3*i];vertices[3*i+2].y=.25f;
    }
    Stage s={.base=pixels,.h=&h,.obj=objects,.tex=textures,.batch=batches,.vert=vertices,.idx=indices,
        .sky_explicit=1,.instances=&instance,.instance_count=1,.object_instance=instances};
    StageRenderHeader render={.stage=6,.records=4,.near_objects=2,.objects=5,.batches=BATCHES};
    StageRenderRecord records[]={{.kind=0,.lod2=400.f*400.f},{.kind=1,.lod2=250.f*250.f},
        {.kind=1,.lod2=400.f*400.f,.position={0,0,500}}, {.kind=1,.lod2=250.f*250.f,.position={0,0,500}}};
    StageBuildingDepth depth={.near_count=1,.far_count=2};
    unsigned char choice[4]={0},hidden[4]={0};unsigned short qualified[4]={0};
    source_render.owner=&s;source_render.h=&render;source_render.record=records;
    source_render.choice=choice;source_render.prop_hidden=hidden;source_render.qualified=qualified;
    source_render.view_valid=source_render.background_visible=1;source_render.sector=-1;
    stage_set_source_rendering(0,1,0);stage_prepare_reuse_mode(1);stage_prepare_object_passes(&s);prepare_batch_bounds(&s);
    const float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};float planes[6][4],guard[6][4];clip_planes(clip,planes,guard);
    for(unsigned exact=0;exact<2;exact++)for(unsigned st=5;st<=6;st++)for(unsigned list=0;list<2;list++){
        source_render.building_depth=exact ? &depth:NULL;render.stage=st;stage_visible_list_mode(list);
        for(unsigned trial=0;trial<sizeof modes/sizeof *modes;trial++)for(unsigned repeat=0;repeat<2;repeat++){
            stage_frame_begin();stage_prepare_draw(&s,planes,clip,0);grind_tour_set_filter(modes[trial]);
            seen=draw_count=0;memset(emitted,0,sizeof emitted);memset(triangles,0,sizeof triangles);
            record_reset();stage_draw(&s,planes,clip,0);
            assert(seen==(1u<<BATCHES)-1 && draw_count==BATCHES);
            assert(triangles[FPS_GEOMETRY_CITY_NEAR]==3 && triangles[FPS_GEOMETRY_CITY_FAR]==9);
            if(!trial && !repeat){memcpy(baseline,emitted,sizeof baseline);memcpy(baseline_order,order,sizeof order);}
            for(unsigned id=0;id<BATCHES;id++){
                unsigned expected=originally_flat|(st==6 ? flat[trial]:0);
                assert(emitted[id].sampled==!(expected&(1u<<id)));
                Draw original=baseline[id];original.sampled=emitted[id].sampled;
                assert(!memcmp(&original,&emitted[id],sizeof original));
            }
            assert(!memcmp(order,baseline_order,sizeof order));
        }
    }
    stage_prepared_forget();memset(&source_render,0,sizeof source_render);free(s.object_passes);free(s.batch_bounds);
    puts("Grind building texture checks passed for stage, placement, LOD, material, pass and restoration");
}
