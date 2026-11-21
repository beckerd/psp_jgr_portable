/* Exercise actual source selection and retained draw-list invalidation on
   an unchanged camera, including restoration after every diagnostic mode. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
static unsigned selected_mode;
#if JGR_VIEW_DIAGNOSTIC
unsigned view_probe_mode(void){return selected_mode;}
#else
void fps_profile_geometry(unsigned group,unsigned triangles){(void)group;(void)triangles;}
unsigned savings_probe_mode(void){return selected_mode;}
int savings_probe_active(void){return selected_mode!=0;}
#endif
static uint64_t draw(Stage *s,const float planes[6][4],const float clip[16],unsigned mode)
{
    selected_mode=mode;stage_frame_begin();record_reset();stage_draw(s,planes,clip,0);
    return draw_hash;
}
int main(void)
{
    unsigned char pixel=0;
    JgsHeader header={.n_obj=5,.n_batch=5};
    JgsObj objects[5]={0};JgsBatch batches[5]={0};JgsVert vertices[15]={0};
    unsigned short indices[3]={0,1,2};
    for(unsigned i=0;i<5;i++) {
        objects[i]=(JgsObj){.r=.5f,.first_batch=i,.n_batch=1,.pad=i<3?i+1:i-1,.flags=i>=3?JGS_O_FAR:0};
        batches[i]=(JgsBatch){.n_vert=3,.n_idx=3,.vert_off=i*3,.flags=JGS_B_NOTEX};
        vertices[i*3]=(JgsVert){.x=-.3f,.y=-.3f,.color=0xff000000u+i*0x00332211u};
        vertices[i*3+1]=vertices[i*3];vertices[i*3+1].x=.3f;
        vertices[i*3+2]=vertices[i*3];vertices[i*3+2].x=0;vertices[i*3+2].y=.3f;
    }
    Stage s={.base=&pixel,.h=&header,.obj=objects,.batch=batches,.vert=vertices,.idx=indices,.sky_explicit=1};
    StageRenderHeader rh={.stage=2,.records=3,.near_objects=3,.objects=5,.batches=5};
    StageRenderRecord records[3]={
        {.near_first=0,.near_count=1,.far_first=3,.kind=2},
        {.near_first=1,.near_count=1,.far_first=3,.far_count=1,.kind=1,.lod2=90000,.position={200,0,0}},
        {.near_first=2,.near_count=1,.far_first=4,.far_count=1,.kind=9,.lod2=25600,.position={100,0,0}}
    };
    unsigned char choices[3]={0},hidden[3]={0};unsigned short qualified[3]={0};
    source_render.owner=&s;source_render.h=&rh;source_render.record=records;
    source_render.choice=choices;source_render.prop_hidden=hidden;source_render.qualified=qualified;
    source_render.view_valid=1;source_render.forward[2]=1;source_render.sector=-1;
    stage_set_source_rendering(0,1,0);stage_prepare_reuse_mode(1);
    stage_prepare_object_passes(&s);prepare_batch_bounds(&s);
    float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},planes[6][4],guard[6][4];clip_planes(clip,planes,guard);
    uint64_t baseline=draw(&s,planes,clip,0);assert(draw_calls==3);
    assert(choices[0]==1 && choices[1]==1 && choices[2]==1);
#if JGR_VIEW_DIAGNOSTIC
    for(unsigned repeat=0;repeat<3;repeat++){
        draw(&s,planes,clip,VIEW_NO_CITY);assert(!draw_calls && !stage_prepared.pending);
        draw(&s,planes,clip,VIEW_NO_CITY);assert(!draw_calls && stage_prepared.reused);
        draw(&s,planes,clip,VIEW_NO_BUILDINGS);assert(!choices[0] && choices[1] && choices[2] && draw_calls==2);
        draw(&s,planes,clip,VIEW_NO_STREET_PROPS);assert(choices[0] && choices[1] && !choices[2] && draw_calls==2);
        assert(draw(&s,planes,clip,VIEW_NORMAL)==baseline && draw_calls==3);
    }
#else
    for(unsigned repeat=0;repeat<3;repeat++)for(unsigned mode=1;mode<SAVINGS_MODES;mode++) {
        uint64_t changed=draw(&s,planes,clip,mode);
        if(mode==SAVINGS_NO_BUILDINGS){assert(!choices[0] && choices[1]==1 && choices[2]==1 && draw_calls==2);}
        else if(mode==SAVINGS_NO_SCENERY){assert(choices[0]==1 && !choices[1] && !choices[2] && draw_calls==1);}
        else if(mode==SAVINGS_LOD50 || mode==SAVINGS_COMBINED) {
            assert(choices[0]==1 && choices[1]==2 && choices[2]==2 && draw_calls==3);
            assert(changed!=baseline);
        }
        if(mode==SAVINGS_CITY_NO_NEAR || mode==SAVINGS_CITY_NO_OPAQUE)assert(!draw_calls);
        if(mode==SAVINGS_CITY_NO_FAR || mode==SAVINGS_CITY_NO_ALPHA)assert(draw_calls==3);
        assert(!stage_flat);
        assert(draw(&s,planes,clip,mode)==changed); /* identical view can reuse within mode */
        assert(draw(&s,planes,clip,0)==baseline && draw_calls==3);
        assert(choices[0]==1 && choices[1]==1 && choices[2]==1);
    }
#endif
    /* Mixed source near/far and material passes, including scan fallback. */
    records[2].position[0]=400;batches[0].flags|=JGS_B_ALPHA;
    free(s.object_passes);s.object_passes=NULL;stage_prepare_object_passes(&s);
    for(unsigned scan=0;scan<2;scan++) {
        stage_visible_list_mode(!scan);stage_prepared_forget();
        baseline=draw(&s,planes,clip,0);assert(draw_calls==3 && choices[2]==2);
#if JGR_VIEW_DIAGNOSTIC
        draw(&s,planes,clip,VIEW_NO_CITY_OPAQUE);assert(draw_calls==1);
        draw(&s,planes,clip,VIEW_NO_CITY_ALPHA);assert(draw_calls==2);
        draw(&s,planes,clip,VIEW_NO_TESTED_DRAWS);assert(!draw_calls);
#else
        assert(draw(&s,planes,clip,SAVINGS_CITY_NO_NEAR)!=baseline && draw_calls==1);
        assert(choices[0]==1 && choices[1]==1 && choices[2]==2);
        draw(&s,planes,clip,SAVINGS_CITY_NO_FAR);assert(draw_calls==2);
        draw(&s,planes,clip,SAVINGS_CITY_NO_OPAQUE);assert(draw_calls==1);
        draw(&s,planes,clip,SAVINGS_CITY_NO_ALPHA);assert(draw_calls==2);
#endif
        assert(draw(&s,planes,clip,0)==baseline);
    }
    stage_prepared_forget();memset(&source_render,0,sizeof source_render);
    free(s.object_passes);free(s.batch_bounds);
    puts("savings city policy checks passed: actual near/far selection, category rejection, retained-list invalidation and exact restoration");
}
