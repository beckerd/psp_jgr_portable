#define JGR_CITY_HUNT 1
#define JGR_RENDER_ISOLATION 1
#define JGR_VIEW_CAPTURE 1
#define JGR_DIAGNOSTICS 1
#define JGR_FPS_LOGGING 1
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
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
static unsigned raster_mask,masked_packets,packets;
static unsigned geometry[FPS_GEOMETRY_GROUPS];
void fps_profile_geometry(unsigned group,unsigned triangles){assert(group<FPS_GEOMETRY_GROUPS);geometry[group]=triangles;}
void gfx_raster_override(int masked){raster_mask=!!masked;}
static void ge_submit_call(const void *p)
{packets++;masked_packets+=raster_mask;record_bytes(&p,sizeof p);}
static void draw_hunt(Stage *s,const float planes[6][4],const float *clip)
{
    stage_frame_begin();record_reset();packets=masked_packets=0;
    geometry[FPS_GEOMETRY_CITY_NEAR]=geometry[FPS_GEOMETRY_CITY_FAR]=~0u;
    stage_draw(s,planes,clip,0);assert(!raster_mask);
    assert(geometry[FPS_GEOMETRY_CITY_NEAR]==3 && geometry[FPS_GEOMETRY_CITY_FAR]==0);
}
int main(void)
{
    unsigned char pixels[2048]={0};JgsTex tex[2]={{.w=32,.h=32,.off_pix=1024},{.w=32,.h=32,.off_pix=1024,.flags=JGS_TEX_ALPHA}};
    JgsHeader h={.n_tex=2,.n_obj=1,.n_batch=3,.n_vert=3,.n_idx=3};
    JgsVert v[3]={{.x=-.3f,.y=-.3f,.color=~0u},{.x=.3f,.y=-.3f,.color=~0u},{.y=.3f,.color=~0u}};
    unsigned short idx[3]={0,1,2};JgsBatch b[3]={{.n_vert=3,.n_idx=3},{.tex=1,.n_vert=3,.n_idx=3,.flags=JGS_B_ALPHA},{.n_vert=3,.n_idx=3,.flags=JGS_B_NOTEX}};
    JgsObj o={.r=.5f,.n_batch=3};
    Stage s={.base=pixels,.h=&h,.tex=tex,.obj=&o,.batch=b,.vert=v,.idx=idx};
    float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},planes[6][4];clip_planes(clip,planes,planes);
    unsigned stats[4],cut;
    stage_prepare_object_passes(&s);prepare_batch_bounds(&s);
    for(unsigned cached=0;cached<2;cached++) {
        command_owner=&s;command_count=3;command_cache_enabled=cached ? 2:0;
        stage_city_hunt_begin(&s);draw_hunt(&s,planes,clip);uint64_t normal=draw_hash;
        stage_city_hunt_frame(stats);assert(stats[0]==0 && stats[2]==3 && !stats[3]);
        assert(stage_city_hunt_partition(HUNT_MATERIAL,0,0,1025,&cut)==3 && cut==0);
        assert(stage_city_hunt_partition(HUNT_BATCH,514,0,8191,&cut)==1 && cut==1);
        FILE *dump=tmpfile();assert(dump);h.n_tex=600;
        stage_city_hunt_dump(&s,dump);h.n_tex=2;fclose(dump);
        stage_city_hunt_select(HUNT_MATERIAL,0,514,514);draw_hunt(&s,planes,clip);
        stage_city_hunt_frame(stats);assert(stats[0]==1 && stats[1]==3 && stats[2]==3 && !stats[3]);
        assert(draw_hash==normal);if(cached)assert(packets==3 && masked_packets==1);
        stage_city_hunt_select(HUNT_BATCH,0,0,0);draw_hunt(&s,planes,clip);
        stage_city_hunt_frame(stats);assert(stats[0]==1 && draw_hash==normal);
        /* Other Stage callers after city completion cannot inherit its mask. */
        unsigned before=city_hunt_stage.total;StagePropPrepared prep={.mask=0};
        stage_draw_prepared_object(&s,0,&prep,0,0,1,NULL,NULL);
        assert(!raster_mask && city_hunt_stage.total==before);
        stage_city_hunt_end();draw_hunt(&s,planes,clip);assert(!raster_mask);
    }
    /* Force the ordinary clipped geometry entrance. */
    command_cache_enabled=0;stage_city_hunt_begin(&s);stage_city_hunt_select(HUNT_MATERIAL,0,0,1025);
    stage_city_hunt_draw_begin(&s);draw_batch(&s,b,planes,planes,1);stage_city_hunt_draw_end();
    stage_city_hunt_frame(stats);assert(stats[0]==1 && !raster_mask);
    Stage large=s;large.batch=calloc(HUNT_BATCHES+1,sizeof *large.batch);assert(large.batch);
    stage_city_hunt_begin(&large);stage_city_hunt_draw_begin(&large);stage_city_hunt_visit(&large,large.batch+HUNT_BATCHES);stage_city_hunt_draw_end();
    stage_city_hunt_frame(stats);assert(stats[3] && !raster_mask);stage_city_hunt_end();
    free(large.batch);free(s.object_passes);free(s.batch_bounds);
    puts("city raster checks passed: real cached/clipped renderer, material/pass selection, geometry preserved, prop isolation, overflow restoration");
}
