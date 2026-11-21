/* Execute cached GE material packets and the real fallback clipper. Compare
   ordered potentially visible geometry/state while the camera moves; cached
   plans persist between candidate frames, including invalidations/evictions. */
#define STAGE_CLIP_TEST_NO_MAIN 1
#include "stage_screen_cached.c"
static uint64_t plan_bounds[2],plan_tests[2],plan_draws[2],plan_triangles[2];
static unsigned plan_cases;
static unsigned char plan_fragment_memory[128u*1024u] __attribute__((aligned(64)));
static uint64_t plan_classified[2];
static void plan_view(Stage *s,const float eye[3],const float forward[3],const float clip[16],int sector,int report)
{
    float guard[6][4];clip_planes(clip,proof_planes,guard);proof_stage=s;
    float tangent=sqrtf((clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14])/(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]));
    stage_render_sector(s,sector);stage_render_view(s,eye,forward,tangent,NULL);stage_draw_distance(s,1200);
    uint64_t hash=0;unsigned triangles=0;StageProfile ref={0};
    for(unsigned mode=0;mode<2;mode++) {
        unsigned builds_before=city_plan_work[3];
        stage_city_plan_mode(mode);screen_group_reject=1;
        visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
        stage_frame_begin();record_reset();profile=(StageProfile){0};
        visible_hash=UINT64_C(1469598103934665603);visible_triangles=0;
        stage_draw(s,proof_planes,clip,0);
        if(!mode){hash=visible_hash;triangles=visible_triangles;ref=profile;}
        else if(hash!=visible_hash || triangles!=visible_triangles) {
            fprintf(stderr,"plan mismatch case=%u sector=%d triangles=%u/%u\n",plan_cases,sector,triangles,visible_triangles);abort();
        }
        plan_bounds[mode]+=profile.mesh_bound_tests;plan_tests[mode]+=profile.tested_triangles;
        plan_draws[mode]+=profile.draw_calls;plan_triangles[mode]+=profile.fast_triangles+profile.clipped_vertices/3;
        plan_classified[mode]+=profile.classified_vertices+(city_plan_work[3]-builds_before);
    }
    if(report)printf("plan view=%u tests=%u/%u bounds=%u/%u draws=%u/%u submitted=%u/%u hits=%u builds=%u build_vertices=%u failures=%u\n",
        plan_cases,ref.tested_triangles,profile.tested_triangles,ref.mesh_bound_tests,profile.mesh_bound_tests,
        ref.draw_calls,profile.draw_calls,ref.fast_triangles+ref.clipped_vertices/3,profile.fast_triangles+profile.clipped_vertices/3,
        city_plan_work[1],city_plan_work[2],city_plan_work[3],city_plan_work[5]);
    plan_cases++;
}
static void plan_stage(const char *path)
{
    Stage s={0};load(&s,path);s.sky_explicit=1;prepare_clip_groups(&s);
    command_owner=&s;command_count=s.h->n_batch;
    if(command_count>sizeof command_packets/sizeof command_packets[0])command_count=sizeof command_packets/sizeof command_packets[0];
    fragment_cache_bind(&s,plan_fragment_memory,sizeof plan_fragment_memory);
    char side[1024];strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
    strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));visibility_early_boxes=1;
    assert(!citysky_bind_stage(&s,source_render.h->stage));
    if(source_render.h->stage==1) {
        const unsigned bits[16]={0xbf79c2a1,0x00000000,0xbe093f1c,0x443b5b89,0xbcb3778f,0x3fdd7d85,0x3e234be1,0x423e59dc,
            0xbe0acde5,0xbdbdbe50,0x3f7c9855,0x447ccfb5,0xbe0ac46c,0xbdbdb15d,0x3f7c8718,0x44805f29};
        float exact[16];memcpy(exact,bits,sizeof exact);
        for(unsigned i=0;i<40;i++)plan_view(&s,(float[3]){893.439941f,67.856659f,-911.984009f},exact+12,exact,38,i==0 || i==39);
        for(unsigned sequence=0;sequence<4;sequence++)for(unsigned frame=0;frame<96;frame++) {
            float t=(float)frame,eye[3]={893.44f+t*(sequence&1 ? 1.f:.1f),67.86f,-911.98f+t*.2f},clip[16],f[3];
            clip_camera(eye,-.1365f+t*(sequence&2 ? .018f:.001f),-.09f+.06f*sinf(t*.02f),1.0f,8,60000,clip,f);
            plan_view(&s,eye,f,clip,38,frame==95);
        }
        /* Moving through the slow hardware capture, then stopping without
           changing modes. Exercise higher terrain and the opposite facing. */
        for(unsigned frame=0;frame<96;frame++) {
            float t=(float)(frame<48 ? frame:47);
            float eye[3]={915.51f+t*.5f,77.56f+4.f*sinf(t*.15f),-549.80f-t},clip[16],f[3];
            clip_camera(eye,-2.718f+t*.025f,-.09f,1.0f,8,60000,clip,f);
            plan_view(&s,eye,f,clip,41,frame==0 || frame==47 || frame==95);
        }
    }
    for(unsigned sector=0;sector<source_render.h->sectors;sector+=12) {
        const StageRenderRecord *r=source_render.record+(sector*7)%source_render.h->records;
        for(unsigned frame=0;frame<24;frame++) {
            float eye[3]={r->position[0]+30+frame*.5f,r->position[1]+18,r->position[2]+40-frame*.8f},clip[16],f[3];
            clip_camera(eye,sector*.41f+frame*.009f,-.2f+frame*.003f,frame&8 ? 1.4f:1.2f,frame&16 ? 1:8,6000,clip,f);
            plan_view(&s,eye,f,clip,sector,0);
        }
    }
    point_cache_clear(&s);assert(city_plan_owner==NULL); /* vertex mutation invalidates recipes too */
    stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
    free(s.clip_groups);free(s.object_passes);if(!s.batch_bounds_borrowed)free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
}
static void plan_limits(void)
{
    StageBatchBound b={0,0,0,1};float a[6][4]={{1,0,0,10}},q[6][4];memcpy(q,a,sizeof q);
    assert(city_plan_planes_valid(&b,a,q,1,32));q[0][3]+=16;assert(!city_plan_planes_valid(&b,a,q,1,32));
    q[0][3]=NAN;assert(!city_plan_planes_valid(&b,a,q,1,32));
    assert(city_plan_planes_valid(&b,a,q,0,32));
    Stage s={0};JgsHeader h={.n_batch=1,.n_vert=3,.n_idx=3};JgsBatch batch={.n_vert=3,.n_idx=3};
    JgsVert v[3]={{.x=0,.y=0,.z=0},{.x=1,.y=0,.z=0},{.x=0,.y=1,.z=0}};
    unsigned short ix[3]={0,1,2};s.h=&h;s.batch=&batch;s.batch_bounds=&b;s.vert=v;s.idx=ix;
    stage_prepared.owner=&s;
    for(unsigned p=0;p<6;p++){stage_prepared.guard[p][0]=1;stage_prepared.guard[p][3]=100;}
    memcpy(stage_prepared.planes,stage_prepared.guard,sizeof stage_prepared.planes);
    stage_city_plan_mode(1);city_plan_frame++;city_plan_budget=0;StageIndexRuns runs;
    assert(!city_plan_runs(&s,&batch,stage_prepared.planes,1,&runs));
    city_plan_budget=3;assert(city_plan_runs(&s,&batch,stage_prepared.planes,1,&runs));
    assert(runs.count==1 && runs.indices==3 && city_plan_budget==0);
    assert(city_plan_runs(&s,&batch,stage_prepared.planes,1,&runs));
    assert(!city_plan_runs(&s,&batch,q,1,&runs)); /* transformed/local space */
    stage_prepared.guard[0][3]=0;stage_prepared.planes[0][3]=0;
    assert(!city_plan_runs(&s,&batch,stage_prepared.planes,1,&runs)); /* unsafe current camera */
    stage_plan_clear(NULL);stage_prepared_forget();
}
#ifdef JGR_TEST_CURRENT_COUNTS
static void current_limits(void);
#endif
int main(int argc,char **argv)
{
#ifdef JGR_TEST_CURRENT_COUNTS
    current_limits();
#endif
    plan_limits();assert(argc>1);char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    for(unsigned cached=0;cached<2;cached++) {
        command_cache_enabled=cached ? 2:0;
        for(int i=1;i<argc;i++)plan_stage(argv[i]);
    }
    assert(city_plan_work[1] && plan_tests[1]<plan_tests[0] && plan_bounds[1]<plan_bounds[0] &&
           /* Partial plans replace point-cache traversal with direct
              current-view checks on their small uncertain subset. */
           (JGR_CITY_PARTIAL || plan_classified[1]<plan_classified[0]));
    printf("city plan checks passed views=%u tests=%llu/%llu bounds=%llu/%llu draws=%llu/%llu submitted=%llu/%llu\n",plan_cases,
        (unsigned long long)plan_tests[0],(unsigned long long)plan_tests[1],(unsigned long long)plan_bounds[0],(unsigned long long)plan_bounds[1],
        (unsigned long long)plan_draws[0],(unsigned long long)plan_draws[1],(unsigned long long)plan_triangles[0],(unsigned long long)plan_triangles[1]);
    printf("classification including plan builds=%llu/%llu build_classifications=%u\n",
        (unsigned long long)plan_classified[0],(unsigned long long)plan_classified[1],city_plan_work[3]);
#ifdef JGR_TEST_CURRENT_COUNTS
    assert(current_calls && current_grouped && current_plain && current_live && current_saved_planes);
    printf("current-view fallback calls=%u grouped=%u plain=%u uncertain=%u\n",
        current_calls,current_grouped,current_plain,current_live);
#endif
    return 0;
}
