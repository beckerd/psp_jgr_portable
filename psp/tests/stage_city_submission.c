#define JGR_CITY_SUBMISSION 1
#define JGR_RENDER_ISOLATION 1
#define JGR_VIEW_CAPTURE 1
#define JGR_DIAGNOSTICS 1
#define JGR_FPS_LOGGING 1
#if JGR_CITY_HYPOTHESES
static unsigned test_city_clock_reads;
#define JGR_TEST_CITY_CLOCK() (++test_city_clock_reads)
#endif
#define JGR_TEST_STAGE_COMMANDS 1
#define GU_CALL 1
static void sceGuStart(int kind,void *p){(void)kind;(void)p;}
static int sceGuFinish(void){return 0;}
static void sceKernelDcacheWritebackInvalidateRange(const void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
static void ge_submit_call(const void *);
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
void fps_profile_geometry(unsigned group,unsigned triangles){(void)group;(void)triangles;}
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
static unsigned packets;
static void ge_submit_call(const void *p){packets++;record_bytes(&p,sizeof p);}
int main(void)
{
    unsigned char pixels[2048]={0};JgsTex tex[2]={{.w=32,.h=32,.off_pix=1024},{.w=32,.h=32,.off_pix=1024,.flags=JGS_TEX_ALPHA}};
    JgsHeader h={.n_tex=2,.n_obj=1,.n_batch=3,.n_vert=3,.n_idx=3};
    JgsVert v[3]={{.x=-.3f,.y=-.3f,.color=~0u},{.x=.3f,.y=-.3f,.color=~0u},{.y=.3f,.color=~0u}};
    unsigned short idx[3]={0,1,2};JgsBatch b[3]={{.n_vert=3,.n_idx=3},{.tex=1,.n_vert=3,.n_idx=3,.flags=JGS_B_ALPHA},{.n_vert=3,.n_idx=3,.flags=JGS_B_NOTEX}};
    JgsObj o={.r=.5f,.n_batch=3};Stage s={.base=pixels,.h=&h,.tex=tex,.obj=&o,.batch=b,.vert=v,.idx=idx};
    float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},planes[6][4];clip_planes(clip,planes,planes);
    stage_prepare_object_passes(&s);prepare_batch_bounds(&s);
    for(unsigned variant=0;variant<3;variant++) {
        unsigned cached=variant==1;
        command_owner=&s;command_count=3;command_cache_enabled=cached ? 2:0;
        stage_frame_begin();stage_prepare_draw(&s,planes,clip,0);
        if(variant==2)for(unsigned pass=0;pass<2;pass++)
            for(unsigned i=0;i<stage_prepared.draw_count[pass];i++)
                stage_prepared.draw[pass ? STAGE_DRAW_ENTRIES-1-i:i].mask=1;
        StagePreparedDraw prepared=stage_prepared;
        unsigned tested=profile.tested_triangles;
        CitySubmissionSample normal,off,restored;
        stage_city_submit_select(&s,0);record_reset();packets=0;stage_draw(&s,planes,clip,0);
        stage_city_submit_sample(&normal);uint64_t normal_hash=draw_hash;
        assert(normal.valid && normal.batches==3 && normal.triangles==3 && normal.entries==3);
        if(cached)assert(packets==3);else assert(draw_triangles==3);
        if(variant==2)assert(profile.tested_triangles>tested);
        StagePropPrepared prop={.mask=0};record_reset();
        stage_draw_prepared_object(&s,0,&prop,0,0,1,NULL,NULL);uint64_t prop_hash=draw_hash;
        stage_prepared=prepared;stage_city_submit_select(&s,ISO_CITY_BYPASS);
        record_reset();packets=0;stage_draw(&s,planes,clip,0);stage_city_submit_sample(&off);
        assert(off.valid && !off.batches && !off.triangles && !packets && !draw_triangles);
        assert(off.signature==normal.signature && off.entries==normal.entries && off.objects==normal.objects);
        assert(!stage_prepared.pending && stage_prepared.ready);
        assert(!memcmp(prepared.objects,stage_prepared.objects,sizeof prepared.objects));
        assert(!memcmp(prepared.batches,stage_prepared.batches,sizeof prepared.batches));
        assert(prepared.cone_count==stage_prepared.cone_count);
        assert(!memcmp(prepared.cones,stage_prepared.cones,sizeof prepared.cones));
        assert(!gu.enabled[GU_TEXTURE_2D] && !gu.enabled[GU_ALPHA_TEST] && !gu.enabled[GU_BLEND] && gu.enabled[GU_CULL_FACE]);
        /* Props after the city are still submitted, even from the same bank. */
        record_reset();stage_draw_prepared_object(&s,0,&prop,0,0,1,NULL,NULL);assert(draw_hash==prop_hash);
        assert(s.drawn_batches>0);stage_city_submit_sample(&restored);assert(!restored.batches);
        stage_prepared=prepared;stage_city_submit_select(&s,ISO_CITY);record_reset();stage_draw(&s,planes,clip,0);
        stage_city_submit_sample(&restored);assert(restored.batches==normal.batches && draw_hash==normal_hash);
        stage_prepared=prepared;stage_city_submit_select(NULL,0);record_reset();stage_draw(&s,planes,clip,0);
        assert(draw_hash==normal_hash);
#if JGR_CITY_HYPOTHESES
        /* Actual nested material/geometry scopes must preserve emitted
           output and remain exclusive under both filtered modes. */
        const unsigned modes[]={0,64,128,0};
        for(unsigned n=0;n<4;n++) {
            unsigned mode=modes[n];stage_city_profile_select(mode);
            stage_prepared=prepared;stage_city_submit_select(&s,mode);
            unsigned reads=test_city_clock_reads;
            stage_city_profile_begin(&s,0);stage_city_profile_end();
            record_reset();stage_city_profile_begin(&s,1);stage_draw(&s,planes,clip,0);stage_city_profile_end();
            assert(draw_hash==normal_hash);
            StageCityProfile timed;stage_city_profile_get(&timed);
            assert(!timed.timing.errors && timed.timing.enabled==!!mode);
            unsigned sum=0;for(unsigned k=0;k<CITY_PHASE_COUNT;k++)sum+=timed.timing.phase_us[k];
            assert(sum==timed.timing.prepare_us+timed.timing.draw_us);
            if(!mode)assert(test_city_clock_reads==reads && !timed.timing.clock_reads);
            else assert(test_city_clock_reads-reads==timed.timing.clock_reads);
            if(mode==64) {
                assert(!timed.timing.phase_us[CITY_MATERIAL] && !timed.timing.phase_us[CITY_SUBMISSION]);
                if(variant==2)assert(timed.timing.phase_us[CITY_GEOMETRY]>0);
            }
            if(mode==128) {
                assert(!timed.timing.phase_us[CITY_GEOMETRY] && !timed.timing.phase_us[CITY_INDICES]);
                assert(timed.timing.phase_us[CITY_MATERIAL]+timed.timing.phase_us[CITY_SUBMISSION]>0);
            }
            stage_city_submit_sample(&restored);assert(restored.work[CITY_HYP_draw_calls]==3);
            unsigned fine_reads=test_city_clock_reads;
            record_reset();stage_draw_prepared_object(&s,0,&prop,0,0,1,NULL,NULL);
            assert(draw_hash==prop_hash && fine_reads==test_city_clock_reads);
        }
#endif
    }
    free(s.object_passes);free(s.batch_bounds);
    puts("city submission renderer checks passed: SDK/cached/clipped geometry omitted, admission and cones retained, props live, restoration equivalent");
}
