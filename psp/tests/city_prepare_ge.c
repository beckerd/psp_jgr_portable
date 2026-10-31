/* Native PSP/VFPU/GE preparation lifecycle. Run full and retained timelines
   through the real city renderer, comparing every framebuffer and mask hash.
   PPSSPP validates behavior here; its timings are not hardware evidence. */
#include <assert.h>
#include "stage.c"
#include "citysky.h"
#include "clip_math.h"
#include "ge_list.h"
PSP_MODULE_INFO("City preparation check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);
static unsigned list[1024*1024] __attribute__((aligned(64)));
static unsigned packets[STAGE_COMMAND_BYTES/4] __attribute__((aligned(64)));
volatile HangProgress hang_progress;
void jgr_loading_poll(void){}
void gfx_wait_idle(void){sceGuSync(0,0);}
void *gfx_stage_command_memory(void){return packets;}
unsigned gfx_list_available(void){return sizeof list-((uintptr_t)gu_list->current-(uintptr_t)gu_list->start);}
float fixture_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float fixture_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned fixture_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
unsigned short fixture_kogane[26] __asm__("jgr_ptr_kogane_tunnel_materials_kogane_tunnel_opaque");
StagePedProxyBank fixture_banks[2] __asm__("jgr_data_stage_ped_proxy_data_stage_ped_proxy_banks");
#define FRAMES 80u
typedef struct {uint64_t pixels,admission;unsigned visible;} Result;
static Result reference[FRAMES];
static void numbers(const char *path,unsigned offset,void *out,unsigned bytes)
{FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,offset,SEEK_SET) && fread(out,1,bytes,f)==bytes);fclose(f);}
static void identity(ScePspFMatrix4 *m)
{memset(m,0,sizeof *m);float *v=(void *)m;v[0]=v[5]=v[10]=v[15]=1;}
static uint64_t hash_bytes(uint64_t h,const void *p,unsigned bytes)
{const unsigned char *v=p;for(unsigned i=0;i<bytes;i++)h=(h^v[i])*UINT64_C(1099511628211);return h;}
static void camera(const float eye[3],float yaw,float clip[16],float planes[6][4],float forward[3])
{
    float c=cosf(yaw),s=sinf(yaw),view[16]={c,0,-s,0,0,1,0,0,-s,0,-c,0,0,0,0,1};
    forward[0]=s;forward[1]=0;forward[2]=c;
    for(unsigned r=0;r<3;r++)view[r*4+3]=-(view[r*4]*eye[0]+view[r*4+1]*eye[1]+view[r*4+2]*eye[2]);
    float p[16]={0};p[0]=1.3f;p[5]=2.3f;p[10]=-6005.f/5995.f;p[11]=-60000.f/5995.f;p[14]=-1;
    for(unsigned r=0;r<4;r++)for(unsigned k=0;k<4;k++){clip[r*4+k]=0;for(unsigned j=0;j<4;j++)clip[r*4+k]+=p[r*4+j]*view[j*4+k];}
    float guard[6][4];clip_planes(clip,planes,guard);
}
static unsigned timeline(FILE *out,Stage *s,int reuse)
{
    stage_prepare_reuse_mode(1);stage_replay_mode(reuse);stage_prepared_forget();
    visibility_selection.valid=0;occlusion_idle_searches=occlusion_backoff=0;
    source_render.previous_special=source_render.special=0;
    stage_render_background(s,1);stage_render_mission(s,38,0);
    point_cache_clear(s);fragment_entries=fragment_used=fragment_full=0;
    stage_plan_clear(NULL);city_plan_frame=0;
    unsigned point_before=point_serial;
    int prop=0;for(unsigned i=0;i<source_render.h->records;i++)if(source_render.record[i].kind>=9){prop=(int)i+1;break;}
    stage_prop_hide(s,prop,0);unsigned before[6],replay_before[8];stage_prepare_reuse_totals(before);stage_replay_totals(replay_before);
    unsigned errors=0;
    for(unsigned frame=0;frame<FRAMES;frame++) {
        unsigned replay_hits_before=city_replay_work[1];
        float eye[3]={884.493103f,67.856689f,-935.413574f},yaw=.134225f;
        if(frame>=8){eye[0]=907.985107f;eye[2]=-924.453979f;yaw=.331f;}
        if(frame>=16 && frame<24)yaw+=(frame-15)*.03f;
#ifdef JGR_TEST_CITY_CAMERA
        JGR_TEST_CITY_CAMERA(frame,eye,&yaw);
#endif
        float clip[16],planes[6][4],forward[3];camera(eye,yaw,clip,planes,forward);
        stage_frame_begin();assert(!stage_prepared.ready);
        stage_render_sector(s,frame>=40 && frame<44 ? 40:38);
        if(frame==32)stage_prop_hide(s,prop,1);
        if(frame==36)stage_prop_hide(s,prop,0);
        if(frame==56)stage_render_background(s,0);
        if(frame==60)stage_render_background(s,1);
        if(frame==72)stage_replay_mode(0);
        if(frame==76)stage_replay_mode(reuse);
        float player[3]={0};for(unsigned p=0;p<6;p++)for(unsigned k=0;k<3;k++)player[k]+=fixture_volume[p*3+k]/6.f;
        stage_render_view(s,eye,forward,frame>=48 && frame<52 ? .9f:1.f/1.3f,frame>=64 && frame<68 ? player:NULL);
        stage_prepare_draw(s,planes,clip,0);
        if(frame==68){stage_render_background(s,0);stage_render_background(s,1);stage_prepare_draw(s,planes,clip,0);}
        ScePspFMatrix4 projection,id;float *matrix=(void *)&projection;
        for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++)matrix[i*4+j]=clip[j*4+i];
        identity(&id);
        sceKernelDcacheWritebackAll();sceGuStart(GU_DIRECT,list);ge_writeback_begin(list);ge_submit_reset();
        unsigned buffer=(frame&1)*0x44000;
        sceGuDrawBufferList(GU_PSM_5650,(void *)(uintptr_t)buffer,512);
        sceGuDepthMask(GU_FALSE);sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);
        sceGumMatrixMode(GU_PROJECTION);sceGumLoadMatrix(&projection);
        sceGumMatrixMode(GU_VIEW);sceGumLoadMatrix(&id);sceGumMatrixMode(GU_MODEL);sceGumLoadMatrix(&id);sceGumUpdateMatrix();
        stage_draw(s,planes,clip,0);
        /* Check reuse at settled views, rather than a total tied to an
           empty fragment arena. Real cache overflow legitimately retires
           commands that reference its old index payloads. */
        if(reuse && (frame==7 || frame==15 || frame==63 || frame==71 || frame==77))
            assert(city_replay_work[1]==replay_hits_before+1);
        if(frame==78) {
            /* A second city draw changes admission while the first retained
               list is still in flight. Neither recapture nor chain building
               may overwrite that first draw's persistent commands. */
            unsigned pinned[4096];memcpy(pinned,city_chain_cache.words,sizeof pinned);
            unsigned live=city_replay_live;
            stage_render_background(s,0);stage_chain_mode(1);
            stage_draw(s,planes,clip,0);
            if(live)assert(!memcmp(pinned,city_chain_cache.words,sizeof pinned));
            stage_chain_mode(0);stage_render_background(s,1);
        }
        sceGuFinish();ge_writeback_end();sceGuSync(0,0);
        assert(!stage_prepared.pending);
        uint64_t admission=UINT64_C(1469598103934665603);
        admission=hash_bytes(admission,stage_prepared.objects,sizeof stage_prepared.objects);
        admission=hash_bytes(admission,stage_prepared.batches,sizeof stage_prepared.batches);
        admission=hash_bytes(admission,stage_prepared.draw_count,sizeof stage_prepared.draw_count);
        for(unsigned pass=0;pass<2;pass++)for(unsigned i=0;i<stage_prepared.draw_count[pass];i++)
            admission=hash_bytes(admission,stage_prepared.draw+(pass ? STAGE_DRAW_ENTRIES-1-i:i),sizeof(StageDrawEntry));
        const volatile unsigned short *fb=(void *)(0x44000000u+buffer);
        Result result={UINT64_C(1469598103934665603),admission,0};
        for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++){
            unsigned short pixel=fb[y*512+x];result.visible+=pixel!=0x8410;
            result.pixels=(result.pixels^pixel)*UINT64_C(1099511628211);
        }
        unsigned mismatch=reuse && (result.pixels!=reference[frame].pixels || result.admission!=reference[frame].admission);
        errors+=mismatch || !result.visible;if(!reuse)reference[frame]=result;
        fprintf(out,"FRAME reuse=%u frame=%u mismatch=%u visible=%u pixels=%016llx admission=%016llx\n",reuse,frame,mismatch,result.visible,result.pixels,result.admission);fflush(out);
    }
    unsigned work[6];stage_prepare_reuse_totals(work);
    assert(point_owner==s && point_serial>point_before);
    fprintf(out,"POINT_CACHE reuse=%u visits=%u pages=%u fragment_bytes=%u\n",
        reuse,point_serial-point_before,point_pages,fragment_capacity);
    unsigned replay_work[8];stage_replay_totals(replay_work);
    errors+=reuse && ! (replay_work[1]-replay_before[1]);
    fprintf(out,"REPLAY enabled=%u queries=%u hits=%u captures=%u rejected=%u bytes=%u entries=%u tests=%u clip_candidates=%u\n",reuse,
        replay_work[0]-replay_before[0],replay_work[1]-replay_before[1],replay_work[2]-replay_before[2],replay_work[3]-replay_before[3],
        replay_work[4]-replay_before[4],replay_work[5]-replay_before[5],replay_work[6]-replay_before[6],replay_work[7]-replay_before[7]);
    fprintf(out,"WORK reuse=%u requests=%u hits=%u builds=%u errors=%u\n",reuse,work[0]-before[0],work[1]-before[1],work[2]-before[2],errors);fflush(out);
    return errors;
}
int main(void)
{
    FILE *out=fopen("city-prepare-ge-result.txt","wb");assert(out);
    numbers("source_data_mixed_object_view_h__small_0.jsd",48,fixture_small,sizeof fixture_small);
    numbers("source_data_mixed_stage_render_inc__volume_0.jsd",48,fixture_volume,sizeof fixture_volume);
    numbers("source_data_mixed_stage_render_inc__seeds_0.jsd",48,fixture_seeds,sizeof fixture_seeds);
    numbers("source_data_ptr_kogane_tunnel_materials.jsd",64,fixture_kogane,sizeof fixture_kogane);
    numbers("source_data_stage_ped_proxy_data.jsd",4992,fixture_banks,sizeof fixture_banks);
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);
    sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthRange(65535,0);sceGuDepthFunc(GU_GEQUAL);sceGuEnable(GU_DEPTH_TEST);sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);sceGuDisable(GU_LIGHTING);sceGuClearColor(0xff808080);sceGuClearDepth(0);
    sceGuFinish();sceGuSync(0,0);
    Stage s={0};assert(!stage_load(&s,"stage1.jgs"));assert(!stage_render_load(&s,"stage1.jrs"));
    assert(!stage_visibility_load(&s,"stage1.jvo"));assert(!citysky_bind_stage(&s,1));
    stage_apply_sign_offsets(&s);unsigned mesh[6];stage_reduce_city_mesh(&s,mesh);
    stage_cache_textures(&s,NULL,0);stage_city_plan_mode(1);stage_partial_mode(1);stage_palette_mode(1);stage_material_order_mode(1);stage_draw_distance(&s,1200);
    /* This fixture loads textures in RAM. Production borrows its city
       bounds and CPU caches from the command arena only with VRAM textures.
       Reserve the same packet/bound prefix explicitly: otherwise the native
       test silently runs without either the point or joined-index cache. */
    unsigned reserved=(s.h->n_batch*(sizeof command_packets[0]+sizeof(StageBatchBound))+63u)&~63u;
    assert(reserved<sizeof packets);
    fragment_cache_bind(&s,(unsigned char *)packets+reserved,sizeof packets-reserved);
    assert(point_owner==&s && fragment_owner==&s);
    unsigned errors=timeline(out,&s,0);errors+=timeline(out,&s,1);
    unsigned plans[6],partial[6];stage_city_plan_totals(plans);stage_partial_totals(partial);
    fprintf(out,"PLANS queries=%u hits=%u builds=%u classified=%u indices=%u failures=%u partial_batches=%u partial_live=%u\n",
        plans[0],plans[1],plans[2],plans[3],plans[4],plans[5],partial[0],partial[3]);
    fprintf(out,"END frames=%u errors=%u\n",2*FRAMES,errors);fclose(out);
    stage_free(&s);sceGuTerm();sceKernelExitGame();return errors!=0;
}
