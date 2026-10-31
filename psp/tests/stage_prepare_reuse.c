/* Real city timelines: the old full preparation is the oracle. Compare
   geometry/materials, admitted masks and actor cones across warm reuse and
   every public input that can change city admission. */
#define CITY_MESH_TEST_NO_MAIN 1
#define STAGE_COMMAND_TEST_CAPTURE 1
#include "stage_screen_cached.c"
#define PREP_FRAMES 124u
typedef struct {uint64_t geometry,admission;unsigned triangles,cones;} Result;
static Result expected[PREP_FRAMES];
static unsigned cases,hits,builds;
static uint64_t admission_hash(void)
{
    uint64_t saved=draw_hash;draw_hash=UINT64_C(1469598103934665603);
    record_bytes(stage_prepared.objects,sizeof stage_prepared.objects);
    record_bytes(stage_prepared.batches,sizeof stage_prepared.batches);
    record_bytes(stage_prepared.draw_count,sizeof stage_prepared.draw_count);
    for(unsigned pass=0;pass<2;pass++)for(unsigned at=0;at<stage_prepared.draw_count[pass];at++)
        record_bytes(stage_prepared.draw+(pass ? STAGE_DRAW_ENTRIES-1-at:at),sizeof(StageDrawEntry));
    for(unsigned i=0;i<stage_prepared.cone_count;i++) {
        const StageOcclusionCone *cone=stage_prepared.cones+i;
        record_bytes(&cone->count,sizeof cone->count);record_bytes(&cone->far_w,sizeof cone->far_w);
        record_bytes(cone->plane,cone->count*sizeof cone->plane[0]);
        if(plane_occlusion)record_bytes(cone->depth,sizeof cone->depth);
    }
    record_bytes(stage_prepared.cone_ids,stage_prepared.cone_count*sizeof stage_prepared.cone_ids[0]);
    uint64_t result=draw_hash;draw_hash=saved;return result;
}
static void timeline(Stage *s,int enabled)
{
#ifdef JGR_TEST_FRUSTUM_TIMELINE
    test_frustum_enabled=enabled;stage_frustum_forget();
    stage_prepare_reuse_mode(0);stage_prepared_forget();
    unsigned frustum_hits=frustum_work[2];
#else
    stage_prepare_reuse_mode(enabled);stage_prepared_forget();
#endif
    visibility_selection.valid=0;occlusion_idle_searches=occlusion_backoff=0;
    source_render.previous_special=source_render.special=0;
    stage_render_background(s,1);stage_set_visibility(1);stage_set_plane_occlusion(1);
    stage_set_source_rendering(1,1,1);stage_material_order_mode(1);stage_draw_distance(s,1200);
    for(unsigned i=0;i<source_render.h->records;i++)stage_prop_hide(s,(int)i+1,0);
    stage_render_mission(s,38%source_render.h->sectors,0);
    stage_plan_clear(NULL);city_plan_frame=0;
    int prop=0;for(unsigned i=0;i<source_render.h->records;i++)if(source_render.record[i].kind>=9){prop=(int)i+1;break;}
    unsigned before[6];stage_prepare_reuse_totals(before);
    for(unsigned frame=0;frame<PREP_FRAMES;frame++) {
        float eye[3]={871.466553f,67.856567f,-907.988098f};float yaw=.296f;
        if(frame>=16){eye[0]=907.985107f;eye[2]=-924.453979f;yaw=.331f;}
#ifdef JGR_TEST_FRUSTUM_TIMELINE
        eye[0]+=.7f*frame;eye[2]-=.4f*frame;eye[1]+=sinf(frame*.04f)*2;
        yaw+=frame>=24 && frame<40 ? sinf(frame*.3f)*.8f:frame*.004f;
#endif
        float clip[16],planes[6][4],forward[3];camera(eye,yaw,clip,planes,forward);
        if(frame>=116){clip[0]=nextafterf(clip[0],INFINITY);float guard[6][4];clip_planes(clip,planes,guard);}
        unsigned sector=(frame>=40 ? 40:38)%source_render.h->sectors;
        stage_frame_begin();
        /* Even retained cones are unavailable before this frame's proof. */
        assert(!stage_prepared.ready && !stage_ped_proxies.city);
        stage_render_sector(s,(int)sector);
        if(frame==48)stage_render_background(s,0);
        if(frame==52)stage_render_background(s,1);
        if(frame==56)stage_prop_hide(s,prop,1);
        if(frame==60)stage_prop_hide(s,prop,0);
        if(frame==64)stage_set_visibility(0);
        if(frame==68)stage_set_visibility(1);
        if(frame==72)stage_set_plane_occlusion(0);
        if(frame==76)stage_set_plane_occlusion(1);
        if(frame==80)stage_material_order_mode(0);
        if(frame==84)stage_material_order_mode(1);
        if(frame==88)stage_draw_distance(s,700);
        if(frame==92)stage_draw_distance(s,1200);
        float player[3]={0};for(unsigned p=0;p<6;p++)for(unsigned k=0;k<3;k++)player[k]+=test_volume[p*3+k]/6.f;
        stage_render_view(s,eye,forward,frame>=32 ? .9f:1.f/1.3f,frame>=96 && frame<100 ? player:NULL);
        if(frame==104){float bad[3]={NAN,0,0};stage_render_view(s,bad,forward,.9f,NULL);assert(!stage_prepared.retained);}
        int cullmode=frame>=108 && frame<112;
        stage_prepare_draw(s,planes,clip,cullmode);
        if(frame==100) {
            /* Cancel a prepared special-exit draw, then restore its inputs.
               The single-draw expanded coverage still belongs to this draw. */
            stage_render_background(s,0);stage_render_background(s,1);
            stage_prepare_draw(s,planes,clip,cullmode);
        }
        assert(stage_prepared.ready && stage_prepared.pending);
        unsigned after_prepare=prepare_reuse_work[0];
        stage_prepare_draw(s,planes,clip,cullmode);assert(after_prepare==prepare_reuse_work[0]);
        proof_stage=s;memcpy(proof_planes,planes,sizeof proof_planes);
        record_reset();capture_hash=capture_triangles=0;
        stage_draw(s,planes,clip,cullmode);
        assert(stage_prepared.ready && !stage_prepared.pending);
        Result result={capture_hash,admission_hash(),capture_triangles,stage_prepared.cone_count};
        if(!enabled)expected[frame]=result;
        else {
            if(memcmp(&result,expected+frame,sizeof result)) {
                fprintf(stderr,"prep mismatch stage=%u frame=%u geometry=%llx/%llx admission=%llx/%llx triangles=%u/%u cones=%u/%u\n",
                    source_render.h->stage,frame,result.geometry,expected[frame].geometry,result.admission,expected[frame].admission,
                    result.triangles,expected[frame].triangles,result.cones,expected[frame].cones);abort();
            }
            cases++;
        }
    }
    unsigned work[6];stage_prepare_reuse_totals(work);
#ifdef JGR_TEST_FRUSTUM_TIMELINE
    assert(work[1]==before[1]);
    if(enabled){assert(frustum_work[2]>frustum_hits);hits+=frustum_work[2]-frustum_hits;builds+=work[2]-before[2];}
#else
    if(enabled){assert(work[1]-before[1]>70);hits+=work[1]-before[1];builds+=work[2]-before[2];}
    else assert(work[1]==before[1] && work[2]-before[2]>=PREP_FRAMES);
#endif
    printf("prepare stage=%u reuse=%d requests=%u hits=%u builds=%u\n",source_render.h->stage,enabled,
        work[0]-before[0],work[1]-before[1],work[2]-before[2]);
}
#ifdef JGR_TEST_FRUSTUM_TIMELINE
static int frustum_timeline_main(int argc,char **argv)
#else
int main(int argc,char **argv)
#endif
{
    assert(argc>1);char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    capture_unordered=1;capture_visible_only=1;
    static unsigned char cache_memory[128*1024] __attribute__((aligned(64)));
    for(int a=1;a<argc;a++) {
        Stage s={0};load(&s,argv[a]);prepare_clip_groups(&s);
        char side[1024];strcpy(side,argv[a]);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
        strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));
        stage_apply_sign_offsets(&s);assert(!citysky_bind_stage(&s,source_render.h->stage));
        unsigned mesh[6];stage_reduce_city_mesh(&s,mesh);stage_palette_prepare(&s);
        command_cache_enabled=2;stage_city_plan_mode(1);stage_partial_mode(1);stage_palette_mode(1);stage_chain_mode(0);
        fragment_cache_bind(&s,cache_memory,sizeof cache_memory);
        timeline(&s,0);timeline(&s,1);
        stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
        free(s.clip_groups);free(s.object_passes);if(!s.batch_bounds_borrowed)free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    }
    printf("city preparation reuse checks passed: compared_frames=%u hits=%u builds=%u; geometry, materials, masks and actor cones exact\n",cases,hits,builds);
    return 0;
}
