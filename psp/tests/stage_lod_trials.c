/* Exercise authored LOD changes on the shipping city, including its JVO,
   retained draw lists, material batching and exact return to stock output. */
static void observe_triangle(void);
#define JGR_TEST_DRAW_OBSERVER(primitive,format,count,indices,vertices) observe_triangle()
#define STAGE_FAR_BATCH_MAIN unused_far_batch_main
#include "stage_far_batch.c"
static unsigned mip_triangles;
static void observe_triangle(void)
{
    if(!gu.enabled[GU_TEXTURE_2D])return;
    record_bytes(&gu.wrap_u,sizeof gu.wrap_u);record_bytes(&gu.wrap_v,sizeof gu.wrap_v);
    if(gu.maxmips>0) {
#if !JGR_GRIND_VIEW_TRIALS
        float expected=(stage_mips.grind_bank ? GRIND_MIP_BIAS:0.f)+(selected_mode==SAVINGS_CITY_MIP_BIAS ? 1.f:0.f);
        assert(gu.levelmode==GU_TEXTURE_AUTO && gu.levelbias==expected);
#endif
        mip_triangles++;
    }
}
typedef struct {uint64_t hash;unsigned calls,triangles,near,far;} LodDraw;
/* The clip-plan and joined-index caches can warm over several draws in a held
   view. Their packet boundaries may change while the ordered triangles,
   material state and source LOD choices stay identical. */
static int lod_same_output(LodDraw a,LodDraw b)
{return a.hash==b.hash && a.triangles==b.triangles && a.near==b.near && a.far==b.far;}
static LodDraw lod_draw(Stage *s,unsigned mode,const float planes[6][4],const float clip[16])
{
    selected_mode=mode;stage_frame_begin();record_reset();actual_draw_calls=0;mip_triangles=0;
    stage_draw(s,planes,clip,0);
    assert(gu.levelbias==0.f); /* the following sign/actor/HUD draw inherits normal sampling */
    LodDraw out={.hash=draw_hash,.calls=actual_draw_calls,.triangles=draw_triangles};
    for(unsigned i=0;i<source_render.h->records;i++) {
        out.near+=source_render.choice[i]==1;out.far+=source_render.choice[i]==2;
    }
    return out;
}
int main(int argc,char **argv)
{
    assert(argc==3);stage_city_plan_mode(1);stage_partial_mode(1);stage_material_order_mode(1);stage_prepare_reuse_mode(1);
    char directory[4096],path[4096];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    Stage s={0};load(&s,argv[1]);s.sky_explicit=1;prepare_clip_groups(&s);
    strcpy(path,argv[1]);strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
    strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));visibility_early_boxes=1;
    void *vram=memalign(64,1261568);assert(vram);
    int fd=sceIoOpen(argv[1],PSP_O_RDONLY,0);assert(fd>=0);
    unsigned size=(unsigned)sceIoLseek(fd,0,PSP_SEEK_END);
    assert(!read_stage_texture_parts(&s,fd,s.h,size,(StageTextureBudget){vram,1261568,0},argv[1]));sceIoClose(fd);
    stage_apply_sign_offsets(&s);stage_draw_distance(&s,1500);stage_palette_prepare(&s);
    fragment_cache_bind(&s,far_memory,sizeof far_memory);
    unsigned pairs=0,empty=0;selected_mode=SAVINGS_CITY_LOD50;
    for(unsigned i=0;i<source_render.h->records;i++) {
        const StageRenderRecord *r=source_render.record+i;if(!r->lod2)continue;
#if JGR_GRIND_VIEW_TRIALS
        if(r->lod2!=400.f*400.f){assert(stage_render_lod2(&s,r,r->lod2*.5f)==r->lod2);continue;}
#endif
        if(stage_render_lod2(&s,r,r->lod2*.5f)==r->lod2*.25f)pairs++;else empty++;
    }
    /* Malformed/empty alternatives retain stock distance, including an
       empty object range with a positive authored LOD threshold. */
    StageRenderRecord absent={.lod2=160000,.far_first=source_render.h->objects};
    assert(stage_render_lod2(&s,&absent,80000)==160000);
    JgsObj no_mesh={0};Stage zero={.obj=&no_mesh};absent.far_first=0;absent.far_count=1;
    assert(stage_render_lod2(&zero,&absent,80000)==160000);
    printf("CITY_LOD_CONTENT renderable_pairs=%u empty_alternates=%u\n",pairs,empty);assert(pairs);
    FILE *f=fopen(argv[2],"r");assert(f);unsigned sector,views=0,changed_views=0;float eye[3],clip[16];
    unsigned char choices[4096];unsigned modes[]={SAVINGS_SIGN_LOD50,SAVINGS_CITY_LOD50,SAVINGS_SIGN_CITY_LOD50};
    while(fscanf(f,"%u %f %f %f",&sector,eye,eye+1,eye+2)==4) {
        for(unsigned k=0;k<16;k++)assert(fscanf(f,"%f",clip+k)==1);
        float planes[6][4],guard[6][4];clip_planes(clip,planes,guard);
        float n=sqrtf(clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14]);
        float tangent=n/sqrtf(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]);
        stage_render_sector(&s,sector);stage_render_view(&s,eye,clip+12,tangent,NULL);
        lod_draw(&s,SAVINGS_NORMAL,planes,clip); /* warm current-view index packets */
        LodDraw baseline=lod_draw(&s,SAVINGS_NORMAL,planes,clip);
        memcpy(choices,source_render.choice,source_render.h->records);
        unsigned baseline_mip_triangles=mip_triangles;
#if !JGR_GRIND_VIEW_TRIALS
        for(unsigned repeat=0;repeat<2;repeat++) {
            LodDraw texture=lod_draw(&s,SAVINGS_CITY_MIP_BIAS,planes,clip);
            assert(texture.triangles==baseline.triangles);
            assert(mip_triangles==baseline_mip_triangles && texture.near==baseline.near && texture.far==baseline.far);
            assert(!memcmp(choices,source_render.choice,source_render.h->records));
        }
#endif
        printf("CITY_MIP_VIEW zone=%u mip_triangles=%u total_triangles=%u\n",sector,mip_triangles,baseline.triangles);
        LodDraw normal=lod_draw(&s,SAVINGS_NORMAL,planes,clip);
        assert(lod_same_output(normal,baseline));
        unsigned masks[4];memcpy(masks,source_render.sector_mask,sizeof masks);
        for(unsigned m=0;m<3;m++) {
            LodDraw trial=lod_draw(&s,modes[m],planes,clip);unsigned changed=0;
            assert(!memcmp(masks,source_render.sector_mask,sizeof masks));
            for(unsigned i=0;i<source_render.h->records;i++) {
                unsigned a=choices[i],b=source_render.choice[i];assert(!!a==!!b);
                if(a!=b){
                    assert(a==1 && b==2);changed++;
#if JGR_GRIND_VIEW_TRIALS
                    assert(source_render.record[i].lod2==400.f*400.f);
#endif
                }
            }
            if(m==0){
                if(changed || !lod_same_output(trial,baseline))
                    fprintf(stderr,"unchanged city zone=%u changed=%u calls=%u/%u triangles=%u/%u hashes=%llu/%llu\n",sector,changed,baseline.calls,trial.calls,baseline.triangles,trial.triangles,(unsigned long long)baseline.hash,(unsigned long long)trial.hash);
                assert(!changed && lod_same_output(trial,baseline));
            }
            else changed_views+=changed!=0;
            LodDraw retained=lod_draw(&s,modes[m],planes,clip);
            assert(lod_same_output(retained,trial) && stage_prepared.reused);
            stage_prepare_reuse_mode(0);LodDraw fresh=lod_draw(&s,modes[m],planes,clip);stage_prepare_reuse_mode(1);
            assert(lod_same_output(fresh,trial));
            LodDraw restored=lod_draw(&s,SAVINGS_NORMAL,planes,clip);
            assert(lod_same_output(restored,baseline));
            assert(!memcmp(choices,source_render.choice,source_render.h->records));
            printf("CITY_LOD_VIEW zone=%u mode=%u changed_records=%u draws=%u->%u triangles=%u->%u near=%u->%u far=%u->%u\n",
                sector,modes[m],changed,baseline.calls,trial.calls,baseline.triangles,trial.triangles,baseline.near,trial.near,baseline.far,trial.far);
        }
        views++;
    }
    fclose(f);assert(views && changed_views);
    stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);release_stage_data(&s);free(vram);
    printf("city LOD trial checks passed: views=%u; renderable authored pairs, unchanged logical admission, cache invalidation and exact restoration\n",views);
}
