/* Exercise the actual GU submission with near, far, instance, untextured
   and alpha geometry, including same-camera changes during pending prep. */
static void record_submission(const void *indices,const void *vertices,int count);
#define JGR_TEST_DRAW_OBSERVER(p,f,n,i,v) record_submission(i,v,n)
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

static unsigned submitted;
static unsigned geometry[FPS_GEOMETRY_GROUPS];
void fps_profile_geometry(unsigned group,unsigned triangles){geometry[group]+=triangles;}
static void record_submission(const void *indices,const void *vertices,int count)
{
    const unsigned short *ix=indices;const JgsVert *v=vertices;
    for(int i=0;i<count;i+=3) {
        unsigned id=v[ix ? ix[i]:i].color&255u;
        assert(id<12 && !(submitted&(1u<<id)));
        submitted|=1u<<id;
    }
}
int main(void)
{
    const unsigned tex[]={21,39,21,22,23,34,39,14,21,21,39,17};
    const unsigned all=(1u<<12)-1,glass=(7u<<2)|(1u<<9),windows=(3u<<5)|(1u<<10);
    const unsigned expected[]={all,all&~glass,all&~windows,3};
    unsigned char pixels[2048]={0};JgsTex textures[40];
    for(unsigned i=0;i<40;i++)textures[i]=(JgsTex){.w=32,.h=32,.off_pix=1024};
    JgsHeader h={.n_obj=3,.n_batch=12,.n_vert=36,.n_idx=3,.n_tex=40};
    JgsObj objects[]={{.r=.5f,.n_batch=2},
        {.r=.5f,.first_batch=2,.n_batch=7,.flags=JGS_O_FAR,.pad=1},
        {.r=.5f,.first_batch=9,.n_batch=3,.flags=JGS_O_FAR|JGS_O_INSTANCE,.pad=1}};
    JgsBatch batches[12];JgsVert verts[36];unsigned short indices[]={0,1,2},slots[]={0,0,1};
    StageInstance instance={.matrix={1,0,0,0,0,1,0,0,0,0,1,0},.bound={.r=.5f}};
    for(unsigned i=0;i<12;i++) {
        batches[i]=(JgsBatch){.n_vert=3,.n_idx=3,.vert_off=3*i,.tex=tex[i],
            .flags=(i%2 ? JGS_B_ALPHA:0)|(i==8 ? JGS_B_NOTEX:0)};
        verts[3*i]=(JgsVert){.color=0xff000000u+i,.x=-.25f,.y=-.25f};
        verts[3*i+1]=verts[3*i];verts[3*i+1].x=.25f;
        verts[3*i+2]=verts[3*i];verts[3*i+2].y=.25f;
    }
    Stage s={.base=pixels,.h=&h,.obj=objects,.tex=textures,.batch=batches,.vert=verts,.idx=indices,
        .sky_explicit=1,.instances=&instance,.instance_count=1,.object_instance=slots};
    StageRenderHeader rh={.stage=6,.records=1,.near_objects=1,.objects=3,.batches=12};
    StageRenderRecord record={.kind=8,.far_first=1,.far_count=2};
    unsigned char choice=0,hidden=0;unsigned short qualified=0;
    source_render.owner=&s;source_render.h=&rh;source_render.record=&record;
    source_render.choice=&choice;source_render.prop_hidden=&hidden;source_render.qualified=&qualified;
    source_render.view_valid=source_render.background_visible=1;source_render.sector=-1;
    stage_set_source_rendering(0,1,0);stage_prepare_reuse_mode(1);stage_prepare_object_passes(&s);prepare_batch_bounds(&s);
    float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},planes[6][4],guard[6][4];clip_planes(clip,planes,guard);
    unsigned modes[]={0,1,1,2,2,3,3,0,0};
    uint64_t hashes[4]={0};
    for(unsigned stage=5;stage<=6;stage++) {
        rh.stage=stage;
        for(unsigned list=0;list<2;list++) {
            stage_visible_list_mode(list);
            for(unsigned i=0;i<sizeof modes/sizeof modes[0];i++) {
                unsigned mode=modes[i];
                stage_frame_begin();stage_prepare_draw(&s,planes,clip,0);
                unsigned generation=prepare_generation;
                grind_tour_set_filter(mode);
                if(i && mode!=modes[i-1])assert(!stage_prepared.pending && generation!=prepare_generation);
                else assert(stage_prepared.pending && generation==prepare_generation);
                submitted=0;memset(geometry,0,sizeof geometry);record_reset();stage_draw(&s,planes,clip,0);
                assert(submitted==(stage==6 ? expected[mode]:all));
                assert(geometry[FPS_GEOMETRY_CITY_NEAR]==2 && geometry[FPS_GEOMETRY_CITY_FAR]==draw_triangles-2);
                if(i && mode==modes[i-1])assert(stage_prepared.reused);
                if(stage==6) {
                    if(!list)hashes[mode]=draw_hash;
                    else assert(draw_hash==hashes[mode]);
                }
            }
        }
    }
    stage_prepared_forget();memset(&source_render,0,sizeof source_render);
    free(s.object_passes);free(s.batch_bounds);
    puts("Grind tour submission checks passed for every filter, both city traversals, far instances, scope and same-camera restoration");
}
