/* Exercise the route's actual player/camera/lens values with S6M01's
   render records, visibility bank, materials and clipped GU draws. */
#if JGR_GRIND_TEXTURE_TOUR
static void observe_city_sampler(int count,const void *indices,const void *vertices);
#define JGR_TEST_DRAW_OBSERVER(p,f,n,i,v) observe_city_sampler(n,i,v)
#endif
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"
#include "zones.h"
#include "grind_tour.h"
static float SH4_SIN[32768];
#include "tour_poses.inc"
static unsigned geometry[FPS_GEOMETRY_GROUPS];
void fps_profile_geometry(unsigned group,unsigned n){geometry[group]+=n;}

#if JGR_GRIND_TEXTURE_TOUR
static unsigned flat_triangles;
static uint64_t vertex_hash;
static void observe_city_sampler(int count,const void *indices,const void *vertices)
{
    if(!gu.enabled[GU_TEXTURE_2D])flat_triangles+=count/3;
    const unsigned short *ix=indices;const JgsVert *mesh=vertices;
    for(int k=0;k<count;k++){
        const unsigned char *v=(const unsigned char *)(mesh+(ix ? ix[k]:k));
        for(unsigned j=0;j<sizeof *mesh;j++)vertex_hash=(vertex_hash^v[j])*UINT64_C(1099511628211);
    }
}
static void check_city_samplers(Stage *s,const GrindTourView *view,const float planes[6][4],const float clip[16],
                                unsigned near,unsigned far)
{
    unsigned modes[]={GRIND_TOUR_NORMAL,GRIND_TOUR_FLAT_BUILDINGS,GRIND_TOUR_FLAT_FAR_BUILDINGS,
                      GRIND_TOUR_FLAT_FAR_OPAQUE,GRIND_TOUR_FLAT_FAR_ALPHA,
                      GRIND_TOUR_FLAT_FAR_TEXTURE_BASE+23,GRIND_TOUR_FLAT_FAR_TEXTURE_BASE+39,GRIND_TOUR_NORMAL};
    unsigned counts[sizeof modes/sizeof *modes];uint64_t normal_hash=0;
    for(unsigned i=0;i<sizeof modes/sizeof *modes;i++){
        grind_tour_set_filter(modes[i]);stage_frame_begin();record_reset();
        flat_triangles=0;vertex_hash=UINT64_C(1469598103934665603);memset(geometry,0,sizeof geometry);
        stage_draw(s,planes,clip,0);counts[i]=flat_triangles;
        if(!i)normal_hash=vertex_hash;
        assert(vertex_hash==normal_hash && near==geometry[FPS_GEOMETRY_CITY_NEAR] && far==geometry[FPS_GEOMETRY_CITY_FAR]);
    }
    assert(counts[0]==counts[7] && counts[1]>=counts[2]);
    assert(counts[3]+counts[4]==counts[2]+counts[0]);
    assert(counts[5]>=counts[0] && counts[5]<=counts[3] && counts[6]>=counts[0] && counts[6]<=counts[4]);
    if(!strcmp(view->name,"roof-008")){
        /* Independent per-slot omission on the same geometry and authored BLD range. */
        assert(counts[2]-counts[0]==818);
        assert(counts[5]-counts[0]==30 && counts[6]-counts[0]==8);
    }
}
#endif

int main(int argc,char **argv)
{
    assert(argc==3);Stage s={0};load(&s,argv[1]);s.sky_explicit=1;prepare_clip_groups(&s);
    char path[4096],dir[4096];strcpy(dir,argv[1]);*strrchr(dir,'/')=0;
    load_numbers(dir,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(dir,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(dir,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    load_numbers(dir,"source_data_player_fsca.jsd",SH4_SIN,sizeof SH4_SIN);
    strcpy(path,argv[1]);strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
    strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));
    assert(stage_apply_sign_offsets(&s)==40 && !stage_apply_shadow_offsets(&s) && !stage_apply_detached_offsets(&s));
    stage_apply_graffiti_backings(&s);
    Zones z={0};assert(!zones_load(&z,argv[2]));
    unsigned count=sizeof tour_poses/sizeof tour_poses[0];assert(count==24);
    stage_prepare_reuse_mode(1);unsigned no_glass=0,no_windows=0;
    for(unsigned i=0;i<count;i++){
        const GrindTourView *v=tour_poses+i;float forward[]={v->forward_x,0,v->forward_z};
        forward[1]=-sqrtf(fmaxf(0.f,1.f-forward[0]*forward[0]-forward[2]*forward[2]));
        float view[16],proj[16],clip[16],planes[6][4];player_camera_matrix(v->eye,forward,0,view);
        m_perspective(proj,2.f*atanf(240.f/player_camera_focal(13653,640.f,1.f)),480.f/272.f,ge_world_near(8.f),60000.f);
        m_mul(clip,proj,view);frustum_planes(clip,planes);
        int camera_sector=zone_of(&z,v->eye[0],v->eye[1],v->eye[2]);
        int player_sector=zone_of(&z,v->position[0],v->position[1],v->position[2]);
        assert(player_sector==v->zone && camera_sector>=0);
        stage_render_sector(&s,camera_sector);
        stage_render_view(&s,v->eye,forward,1.f/proj[0],v->position);
        stage_draw_distance(&s,stage_gameplay_forward_limit(6));stage_render_background(&s,1);
        unsigned baseline_near=0,far[4]={0};uint64_t hash[4]={0};
        unsigned modes[]={0,1,2,3,0,3,2,1,0};
        for(unsigned j=0;j<9;j++){
            unsigned mode=modes[j];grind_tour_set_filter(mode);
            for(unsigned rep=0;rep<2;rep++){
                stage_frame_begin();record_reset();memset(geometry,0,sizeof geometry);
                stage_draw(&s,planes,clip,0);assert(stage_prepared.draw_valid);
                if(mode==GRIND_TOUR_NORMAL){
                    float moved[16];memcpy(moved,clip,sizeof moved);moved[15]+=1.f;
                    assert(!stage_placed_occluders(&s,moved));
                    assert(stage_placed_occluders(&s,clip)==(stage_actor_occluders(&s)>0));
                }else assert(!stage_placed_occluders(&s,clip));
                unsigned near=geometry[FPS_GEOMETRY_CITY_NEAR],f=geometry[FPS_GEOMETRY_CITY_FAR];
                assert(near+f==draw_triangles && draw_triangles==s.drawn_tris);
                if(!j && !rep)baseline_near=near;
                assert(baseline_near==near);
                if(j<4 && !rep){hash[mode]=draw_hash;far[mode]=f;}
                else assert(hash[mode]==draw_hash && far[mode]==f);
            }
        }
        assert(far[0] && far[0]>=far[1] && far[0]>=far[2] && !far[3]);
#if JGR_CITY_PLAN && JGR_CITY_PARTIAL
        /* Baseline totals independently observed with the packaged EBOOT. */
        if(!strcmp(v->name,"roof-008"))assert(baseline_near==254 && far[0]==1121);
        if(!strcmp(v->name,"reference-30fps"))assert(baseline_near==121 && far[0]==79);
#endif
#if JGR_GRIND_TEXTURE_TOUR
        check_city_samplers(&s,v,planes,clip,baseline_near,far[0]);
#endif
        no_glass+=far[0]-far[1];no_windows+=far[0]-far[2];
        printf("stop=%02u %s player_zone=%d expected_zone=%d camera_zone=%d near=%u far=%u glass_tri=%u window_tri=%u\n",
            i+1,v->name,player_sector,v->zone,camera_sector,baseline_near,far[0],far[0]-far[1],far[0]-far[2]);
    }
    assert(no_glass && no_windows);
    zones_free(&z);stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);release_stage_data(&s);
    printf("Grind tour real city checks passed for %u views, clipped submissions and repeated mode transitions\n",count);
}
