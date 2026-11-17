#define JGR_GPU_FOCUS 1
#define JGR_CITY_SUBMISSION 1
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
static void observe_draw(int,int,int,const void *,const void *);
#define JGR_TEST_DRAW_OBSERVER observe_draw
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
void fps_profile_geometry(unsigned group,unsigned triangles){(void)group;(void)triangles;}
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
typedef struct {uint64_t geometry;unsigned batch,textured,depthmask,depthtest,blend,alpha,cull;} Observed;
static Observed observed[64];static unsigned observed_count;
static void observe_draw(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(observed_count<64 && primitive==GU_TRIANGLES);
    const JgsVert *v=vertices;const unsigned short *ix=indices;
    uint64_t hash=1469598103934665603ull;
    for(int i=0;i<count;i++) {
        const unsigned char *p=(const void *)(v+(ix ? ix[i]:i));
        for(unsigned k=0;k<sizeof *v;k++)hash=(hash^p[k])*1099511628211ull;
    }
    hash=(hash^(unsigned)format)*1099511628211ull;
    observed[observed_count++]=(Observed){hash,v[ix ? ix[0]:0].color&255u,
        gu.enabled[GU_TEXTURE_2D],gu.depthmask,gu.enabled[GU_DEPTH_TEST],
        gu.enabled[GU_BLEND],gu.enabled[GU_ALPHA_TEST],gu.enabled[GU_CULL_FACE]};
}
/* Execute the real renderer's resident-packet entrance through a semantic
   host adapter; +16 is geometry-only, +0 also applies its cached material. */
static void ge_submit_call(const void *address)
{
    const unsigned *p=address;unsigned index=(unsigned)(p-&command_packets[0][0])/STAGE_COMMAND_WORDS;
    unsigned offset=(unsigned)(p-&command_packets[0][0])%STAGE_COMMAND_WORDS;
    assert(index<command_count && (offset==0 || offset==STAGE_COMMAND_PREFIX_WORDS));
    Stage *s=(Stage *)command_owner;const JgsBatch *b=s->batch+index;
    if(!offset) {
        sceGuDisable(GU_CULL_FACE);
        if(b->flags&JGS_B_NOTEX)sceGuDisable(GU_TEXTURE_2D);
        else {sceGuEnable(GU_TEXTURE_2D);bind_tex(s,b->tex);}
    }
    sceGuDrawArray(GU_TRIANGLES,VFMT,b->n_idx,stage_batch_indices(s,b),stage_batch_vertices(s,b));
}
int main(void)
{
    unsigned char pixels[8192]={0};JgsTex tex[61];
    for(unsigned i=0;i<61;i++)tex[i]=(JgsTex){.w=32,.h=32,.off_pix=1024};
    tex[1].flags=JGS_TEX_ALPHA;
    JgsHeader h={.n_tex=61,.n_obj=1,.n_batch=5,.n_vert=15,.n_idx=3};
    JgsVert v[15];JgsBatch b[5];unsigned short idx[]={0,1,2};
    for(unsigned i=0;i<5;i++) {
        v[i*3]=(JgsVert){.x=-.3f,.y=-.3f,.color=0xffffff00u|i};
        v[i*3+1]=v[i*3];v[i*3+1].x=.3f;v[i*3+2]=v[i*3];v[i*3+2].y=.3f;
        b[i]=(JgsBatch){.vert_off=i*3,.n_vert=3,.n_idx=3};
    }
    b[1].tex=1;b[2].flags=JGS_B_ALPHA;b[3].flags=JGS_B_NOTEX;b[4].tex=60;
    JgsObj o={.r=.5f,.n_batch=5};
    Stage s={.base=pixels,.h=&h,.tex=tex,.obj=&o,.batch=b,.vert=v,.idx=idx};
    water_surface.owner=&s;water_surface.data=pixels;
    float clip[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},planes[6][4];clip_planes(clip,planes,planes);
    stage_prepare_object_passes(&s);prepare_batch_bounds(&s);
    for(unsigned variant=0;variant<4;variant++) {
        command_owner=&s;command_count=5;command_cache_enabled=variant ? 2:0;
        if(variant==3) {stage_mips.owner=&s;stage_mips.slot[0]=1;stage_mips.pixels[0][0]=pixels;stage_mips.pixels[0][1]=pixels+512;}
        stage_frame_begin();stage_prepare_draw(&s,planes,clip,0);StagePreparedDraw prepared=stage_prepared;
        if(variant==2) {
            for(unsigned pass=0;pass<2;pass++)for(unsigned i=0;i<prepared.draw_count[pass];i++)
                prepared.draw[pass ? STAGE_DRAW_ENTRIES-1-i:i].mask=1;
            prepared.guard[0][3]=.1f;prepared.planes[0][3]=.1f;
        }
        Observed baseline[64];unsigned total=0;CitySubmissionSample first={0};
        const unsigned modes[]={0,ISO_CITY_TEXTURE,0,ISO_ARROWS,ISO_CITY_NATIVE};
        for(unsigned k=0;k<5;k++) {
            unsigned mode=modes[k];stage_prepared=prepared;record_reset();observed_count=0;
            stage_city_submit_select(&s,mode);stage_draw(&s,planes,clip,0);
            CitySubmissionSample sample;stage_city_submit_sample(&sample);
            assert(sample.valid && !gpu_city.drawing && sample.batches==observed_count);
            assert(sample.texture_eligible==(mode==ISO_CITY_NATIVE ? 0:1));
            assert(sample.texture_disabled==(mode==ISO_CITY_TEXTURE ? 1:0));
            if(!k){memcpy(baseline,observed,sizeof baseline);total=observed_count;first=sample;}
            else {
                assert(observed_count==total && sample.signature==first.signature && sample.triangles==first.triangles);
                for(unsigned j=0;j<total;j++) {
                    Observed expected=baseline[j];
                    if(mode==ISO_CITY_TEXTURE && !expected.batch)expected.textured=0;
                    assert(!memcmp(&observed[j],&expected,sizeof expected));
                }
            }
            assert(!gu.enabled[GU_TEXTURE_2D] && !gu.enabled[GU_BLEND] && !gu.enabled[GU_ALPHA_TEST]);
            /* Borrowing this city bank for later props must not inherit the override. */
            record_reset();observed_count=0;StagePropPrepared prop={.mask=0};
            stage_draw_prepared_object(&s,0,&prop,0,0,1,NULL,NULL);
            for(unsigned j=0;j<observed_count;j++)if(observed[j].batch==0)assert(observed[j].textured);
        }
        stage_city_submit_select(NULL,0);assert(!gpu_city.owner && !gpu_city.drawing);
    }
    free(s.object_passes);free(s.batch_bounds);
    puts("GPU texture renderer checks passed: SDK/cached/clipped/mip paths, exact geometry/order/depth, alpha/water exclusions, later props and restoration");
}
