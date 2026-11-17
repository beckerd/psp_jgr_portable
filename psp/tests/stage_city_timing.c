/* Exercise the shipping configuration: full diagnostics / isolation off,
   exclusive city timing on. Compare actual geometry and latent GU state. */
#define JGR_TEST_STAGE_COMMANDS 1
#define JGR_TEST_GE_WRITEBACK 1
static unsigned test_city_clock_reads;
#define JGR_TEST_CITY_CLOCK() (++test_city_clock_reads)
#define GU_CALL 1
static void sceGuStart(int kind,void *p){(void)kind;(void)p;}
static int sceGuFinish(void){return 0;}
static void sceKernelDcacheWritebackInvalidateRange(const void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
static void ge_submit_call(const void *);
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
static unsigned city_batches,city_batch_open;
static unsigned geometry[FPS_GEOMETRY_GROUPS];
void fps_profile_geometry(unsigned group,unsigned triangles){geometry[group]=triangles;}
void ge_writeback_city_begin(void){assert(!city_batch_open);city_batch_open=1;city_batches++;}
void ge_writeback_city_append_begin(void){ge_writeback_city_begin();}
void ge_writeback_city_end(void){assert(city_batch_open);city_batch_open=0;}
static void ge_submit_call(const void *p){record_bytes(&p,sizeof p);}
int main(void)
{
    assert(!JGR_DIAGNOSTICS && JGR_FPS_LOGGING && JGR_CITY_TIMING);
    unsigned char pixels[2048]={0};
    JgsTex tex[2]={{.w=32,.h=32,.off_pix=1024},{.w=32,.h=32,.off_pix=1024,.flags=JGS_TEX_ALPHA}};
    JgsHeader h={.n_tex=2,.n_obj=1,.n_batch=3,.n_vert=3,.n_idx=3};
    JgsVert v[3]={{.x=-.3f,.y=-.3f,.color=~0u},{.x=.3f,.y=-.3f,.color=~0u},{.y=.3f,.color=~0u}};
    unsigned short idx[3]={0,1,2};
    JgsBatch b[3]={{.n_vert=3,.n_idx=3},{.tex=1,.n_vert=3,.n_idx=3,.flags=JGS_B_ALPHA},
                   {.n_vert=3,.n_idx=3,.flags=JGS_B_NOTEX}};
    JgsObj o={.r=.5f,.n_batch=3};Stage s={.base=pixels,.h=&h,.tex=tex,.obj=&o,.batch=b,.vert=v,.idx=idx};
    float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},planes[6][4];clip_planes(clip,planes,planes);
    stage_prepare_object_passes(&s);prepare_batch_bounds(&s);
    for(unsigned variant=0;variant<3;variant++) {
        command_owner=&s;command_count=3;command_cache_enabled=variant==1 ? 2:0;
        uint64_t baseline=0;StageCityProfile expected={0};
        for(unsigned mode=0;mode<5;mode++) {
            unsigned enabled=mode!=0,detail=mode==1 || mode==3;
            stage_city_profile_mode(enabled);stage_city_profile_detail(mode==1);stage_frame_begin();
            if(mode==3)stage_city_profile_sample(1);
            unsigned reads=test_city_clock_reads;
            stage_city_profile_begin(&s,0);stage_prepare_draw(&s,planes,clip,0);stage_city_profile_end();
            if(variant==2)for(unsigned pass=0;pass<2;pass++)
                for(unsigned i=0;i<stage_prepared.draw_count[pass];i++)
                    stage_prepared.draw[pass ? STAGE_DRAW_ENTRIES-1-i:i].mask=1;
            record_reset();stage_city_profile_begin(&s,1);stage_draw(&s,planes,clip,0);stage_city_profile_end();
            assert(geometry[FPS_GEOMETRY_CITY_NEAR]==3 && !geometry[FPS_GEOMETRY_CITY_FAR]);
            assert(!city_batch_open && city_batches==variant*5+mode+1);
            record_bytes(&gu,sizeof gu);record_bytes(gu_alpha,sizeof gu_alpha);
            record_bytes(gu_uv_offset,sizeof gu_uv_offset);record_bytes(gu_clut_mode,sizeof gu_clut_mode);
            StageCityProfile timed;stage_city_profile_get(&timed);
            assert(!timed.timing.errors && timed.timing.enabled==enabled);
            unsigned sum=0;for(unsigned i=0;i<CITY_PHASE_COUNT;i++)sum+=timed.timing.phase_us[i];
            assert(sum==timed.timing.prepare_us+timed.timing.draw_us);
            assert(test_city_clock_reads-reads==timed.timing.clock_reads);
            if(!enabled){baseline=draw_hash;assert(!sum && !timed.drawn_batches);}
            else {
                assert(draw_hash==baseline && timed.timing.prepare_spans==1 && timed.timing.draw_spans==1);
                assert((timed.timing.phase_us[CITY_SOURCE]>0)==detail && (timed.timing.phase_us[CITY_FRUSTUM]>0)==detail);
                assert((timed.timing.phase_us[CITY_OCCLUSION]>0)==detail && (timed.timing.phase_us[CITY_SUBMISSION]>0)==detail);
                if(!detail)assert(timed.timing.clock_reads==4);
                assert(timed.drawn_batches==3 && timed.drawn_triangles==3);
                assert(timed.calibration_steps==1025 && timed.calibration_us==1025);
                if(variant==1)assert(timed.work.cached_calls==3);
                else assert((timed.timing.phase_us[CITY_MATERIAL]>0)==detail);
                if(variant==2)assert(timed.work.tested_triangles>0 && (timed.timing.phase_us[CITY_GEOMETRY]>0)==detail);
            }
            expected=timed;reads=test_city_clock_reads;
            /* A prop uses the same bank after city close; it cannot pollute
               the city timing or counters even with nested material work. */
            StagePropPrepared prop={.mask=0};record_reset();stage_draw_prepared_object(&s,0,&prop,0,0,1,NULL,NULL);
            stage_city_profile_get(&timed);
            assert(!memcmp(&timed,&expected,sizeof timed) && test_city_clock_reads==reads);
            assert(geometry[FPS_GEOMETRY_CITY_NEAR]==3 && !geometry[FPS_GEOMETRY_CITY_FAR]);
        }
    }
    free(s.object_passes);free(s.batch_bounds);
    puts("city FPS timing checks passed: SDK/cached/clipped output unchanged, exclusive sums, props excluded, diagnostics off");
}
