#define CITY_MESH_TEST_NO_MAIN 1
#define STAGE_COMMAND_TEST_CAPTURE 1
#include "stage_screen_cached.c"
static void retry_nearby_failed_plan(void)
{
    StageBatchBound bound={0,0,0,1};Stage s={0};
    JgsHeader h={.n_batch=1,.n_vert=3,.n_idx=3};JgsBatch b={.n_vert=3,.n_idx=3};
    JgsVert v[3]={{.x=0},{.x=1},{.y=1}};unsigned short ix[3]={0,1,2};
    s.h=&h;s.batch=&b;s.batch_bounds=&bound;s.vert=v;s.idx=ix;
    stage_plan_clear(NULL);stage_prepared.owner=&s;stage_city_plan_mode(1);stage_partial_mode(1);
    for(unsigned p=0;p<6;p++) {
        memset(stage_prepared.guard[p],0,sizeof stage_prepared.guard[p]);
        stage_prepared.guard[p][0]=1;stage_prepared.guard[p][3]=20;
    }
    memcpy(stage_prepared.planes,stage_prepared.guard,sizeof stage_prepared.planes);
    StageIndexRuns runs;city_plan_frame=1;city_plan_budget=3;
    assert(!city_plan_runs(&s,&b,stage_prepared.planes,1,&runs)); /* entirely uncertain */
    unsigned builds=city_plan_work[2];
    city_plan_frame=100;city_plan_budget=3;
    assert(!city_plan_runs(&s,&b,stage_prepared.planes,1,&runs));
    assert(city_plan_work[2]==builds); /* an identical failed view stays cached */
    for(unsigned p=0;p<6;p++)stage_prepared.guard[p][3]=stage_prepared.planes[p][3]=40;
    city_plan_budget=0;
    assert(!city_plan_runs(&s,&b,stage_prepared.planes,1,&runs));
    city_plan_budget=3;
    assert(city_plan_runs(&s,&b,stage_prepared.planes,1,&runs)==1);
    assert(runs.indices==3 && !runs.live_spans && city_plan_work[2]==builds+1);
    stage_plan_clear(NULL);stage_prepared_forget();
}
static void settle_at_recorded_view(Stage *s)
{
    /* PSP capture: approach a nearby view, then stop without resetting modes.
       A failed recipe from the approach must not disable useful work forever. */
    const unsigned bits[16]={0xbf64858c,0,0x3ed4ef5d,0x4491ed84,0x3d8b383a,0x3fdd7d84,0x3e156910,0xc224b460,
        0x3ed75a11,0xbdbdbe54,0x3f671d8a,0x43e70399,0x3ed74b5e,0xbdbdb161,0x3f670dc4,0x43eef38f};
    const float target_eye[3]={874.525208f,67.856712f,-929.975342f};
    stage_partial_mode(1);stage_plan_clear(NULL);
    unsigned early=0,late_builds=0;uint64_t stationary_hash=0;
    for(unsigned frame=0;frame<120;frame++) {
        float clip[16],guard[6][4],eye[3];memcpy(clip,bits,sizeof clip);memcpy(eye,target_eye,sizeof eye);
        if(frame<30) {
            eye[0]+=4;eye[2]-=6;
            for(unsigned r=0;r<4;r++)clip[r*4+3]-=clip[r*4]*4-clip[r*4+2]*6;
        }
        clip_planes(clip,proof_planes,guard);proof_stage=s;
        stage_render_sector(s,38);stage_render_view(s,eye,clip+12,1.f,NULL);stage_draw_distance(s,1200);
        stage_frame_begin();record_reset();profile=(StageProfile){0};capture_hash=capture_triangles=0;
        stage_draw(s,proof_planes,clip,0);
        if(frame==30)stationary_hash=capture_hash;
        if(frame>30)assert(capture_hash==stationary_hash);
        if(frame==46)early=profile.tested_triangles;
        if(frame==100)late_builds=city_plan_work[2];
    }
    /* Wider recipes can finish converging before the early sample. The
       synthetic case above separately requires a changed failed view to
       retry; this real-bank case also requires stable geometry and builds. */
    assert(profile.tested_triangles<=early && city_plan_work[2]==late_builds);
    printf("stationary retry removed %u triangle checks/frame without a mode reset\n",early-profile.tested_triangles);
}
int main(int argc,char **argv)
{
    retry_nearby_failed_plan();
    assert(argc>1);char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    capture_unordered=1;capture_visible_only=1;
    static unsigned char cache_memory[128*1024] __attribute__((aligned(64)));
    uint64_t tests[2]={0};unsigned cases=0;
    for(int a=1;a<argc;a++) {
        Stage s={0};load(&s,argv[a]);prepare_clip_groups(&s);
        char side[1024];strcpy(side,argv[a]);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
        strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));
        stage_apply_sign_offsets(&s);assert(!citysky_bind_stage(&s,source_render.h->stage));
        unsigned mesh[6];stage_reduce_city_mesh(&s,mesh);stage_palette_prepare(&s);
        command_cache_enabled=2;stage_city_plan_mode(1);stage_material_order_mode(1);stage_palette_mode(1);stage_chain_mode(0);
        fragment_cache_bind(&s,cache_memory,sizeof cache_memory);
        if(source_render.h->stage==1)settle_at_recorded_view(&s);
        for(unsigned view=0;view<64;view++) {
            float eye[3]={844.351562f,67.856613f,-937.405823f};float yaw=-.010258f+view*.09817477f;
            capture_view=view%32;capture_variant=0;stage_partial_mode(0);
            for(unsigned warm=0;warm<32;warm++)rendered(&s,eye,yaw,-.09f,38);
            uint64_t hash=capture_hash;unsigned triangles=capture_triangles;
            tests[0]+=profile.tested_triangles;
            stage_partial_mode(1);capture_variant=3;
            for(unsigned warm=0;warm<32;warm++) {
                rendered(&s,eye,yaw,-.09f,38);
                if(hash!=capture_hash || triangles!=capture_triangles) {
                    fprintf(stderr,"partial mismatch stage=%u view=%u warm=%u triangles=%u/%u\n",source_render.h->stage,view,warm,triangles,capture_triangles);abort();
                }
            }
            tests[1]+=profile.tested_triangles;cases++;
        }
        stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
        free(s.clip_groups);free(s.object_passes);if(!s.batch_bounds_borrowed)free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    }
    unsigned work[6];stage_partial_totals(work);assert(work[0] && work[2] && work[3] && work[4]);
    printf("partial plan checks passed: cases=%u tested=%llu/%llu batches=%u source=%u certified=%u live=%u clips=%u vertices=%u\n",cases,tests[0],tests[1],work[0],work[1],work[2],work[3],work[4],work[5]);
}
