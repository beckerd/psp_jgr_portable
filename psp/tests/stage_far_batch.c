/* Compare the ordered triangle stream and effective GPU state, including
   clipping, across sector/camera changes. Also check retained-index lifetime
   separately: host draw stubs consume pointers immediately, unlike the GE. */
#define JGR_TEST_TRIANGLE_STREAM 1
#define STAGE_DISTANCE_NO_MAIN 1
#define JGR_SAVINGS_PROBE 1
#define JGR_GRIND_PROBE 1
#define JGR_FPS_LOGGING 1
#define JGR_DIAGNOSTICS 0
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#include "stage_distance.c"
static unsigned selected_mode,hotspot_mode;
unsigned savings_probe_mode(void){return selected_mode;}
int savings_probe_active(void){return selected_mode!=0;}
void fps_profile_geometry(unsigned group,unsigned triangles){(void)group;(void)triangles;}
static unsigned char far_memory[256*1024] __attribute__((aligned(64)));
static unsigned cases,before_calls,after_calls,compared_triangles;
static void cache_boundaries(void)
{
    unsigned char pixel=0;JgsHeader h={.n_batch=4,.n_vert=12,.n_idx=3};
    JgsVert v[12]={0};unsigned short ix[3]={0,1,2};JgsBatch b[4];
    for(unsigned i=0;i<4;i++)b[i]=(JgsBatch){.vert_off=i*3,.n_vert=3,.n_idx=3,.flags=JGS_B_NOTEX};
    Stage s={.base=&pixel,.h=&h,.batch=b,.vert=v,.idx=ix};StageRenderHeader source={.stage=6};
    source_render.owner=&s;source_render.h=&source;fragment_cache_bind(&s,far_memory,sizeof far_memory);
    stage_prepared.owner=&s;stage_prepared.draw_count[0]=3;
    for(unsigned i=0;i<3;i++)stage_prepared.draw[i]=(StageDrawEntry){.index=i,.flags=STAGE_DRAW_FAR|STAGE_DRAW_OBJECT};
    int texture=-1,two=-1;unsigned depth_bias=0;record_reset();
    assert(stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias)==3);
    assert(actual_draw_calls && fragment_entries==1 && fragment_entry(0)->kind==1);
    unsigned short *first=(void *)fragment_entry(0)->payload;
    for(unsigned i=0;i<9;i++)assert(first[i]==i);
    assert(first[9]==0); /* Last odd halfword is initialized. */
    unsigned written=profile.joined_index_bytes;
    assert(stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias)==3);
    assert(fragment_entries==1 && profile.joined_index_bytes==written);
    stage_prepared.draw[1].index=3;
    assert(stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias)==3);
    assert(fragment_entries==2);for(unsigned i=0;i<9;i++)assert(first[i]==i);
    unsigned short *second=(void *)fragment_entry(1)->payload;
    for(unsigned i=0;i<3;i++)assert(second[i+3]==9+i);
    fragment_slots=fragment_entries;stage_prepared.draw[2].index=1;
    assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias) && fragment_full);
    for(unsigned i=0;i<9;i++)assert(first[i]==i);
    stage_frame_begin();assert(!fragment_entries && !fragment_used && !fragment_full);
    fragment_cache_bind(&s,far_memory,sizeof far_memory);stage_prepared.owner=&s;
    stage_prepared.draw_count[0]=3;
    for(unsigned i=0;i<3;i++)stage_prepared.draw[i]=(StageDrawEntry){.index=i,.flags=STAGE_DRAW_FAR};
    stage_prepared.draw[1].mask=1;
    assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias));
    stage_prepared.draw[1].mask=0;stage_prepared.draw[1].flags=STAGE_DRAW_INSTANCE|STAGE_DRAW_FAR;
    assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias));
    stage_prepared.draw[1].flags=0;
    assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias));
    stage_prepared.draw[1].flags=STAGE_DRAW_FAR;
    assert(!stage_far_batch_draw(&s,0,1,0,stage_prepared.planes,&texture,&two,&depth_bias));
    assert(!stage_far_batch_draw(&s,0,0,1,stage_prepared.planes,&texture,&two,&depth_bias));
    source.stage=5;assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias));source.stage=6;
    h.n_vert=65537;assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias));h.n_vert=12;
    StageBatchGeometry geometry={0};s.geometry=&geometry;
    assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias));s.geometry=NULL;
    unsigned short *replacement[4]={ix,ix,ix,ix};s.native_mesh_indices=replacement;
    assert(!stage_far_batch_draw(&s,0,0,0,stage_prepared.planes,&texture,&two,&depth_bias));s.native_mesh_indices=NULL;
    fragment_cache_forget();stage_prepared_forget();memset(&source_render,0,sizeof source_render);
}
static void compare_view(Stage *s,unsigned sector,const float eye[3],const float clip[16],int cull,int warm)
{
    float planes[6][4],guard[6][4];clip_planes(clip,planes,guard);
    float tangent=sqrtf((clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14])/
        (clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]));
    stage_frame_begin();stage_render_sector(s,sector);stage_render_view(s,eye,clip+12,tangent,NULL);
    stage_prepare_draw(s,planes,clip,cull);
    StagePreparedDraw prepared=stage_prepared;
    /* Both draws start with the same clip-plan history and budget. The
       renderer's clipping plan warm-up is independent of batch joining. */
    CityPlan plans[CITY_PLAN_SLOTS];CityPlanView anchors[CITY_PLAN_VIEWS];
    memcpy(plans,city_plans,sizeof plans);memcpy(anchors,city_plan_views,sizeof anchors);
    unsigned generation=city_plan_view_generation,budget=city_plan_budget;
    const Stage *owner=city_plan_owner;
    selected_mode=hotspot_mode?hotspot_mode:SAVINGS_CITY_UNBATCHED;far_batch_enabled=0;record_reset();actual_draw_calls=0;stage_draw(s,planes,clip,cull);
    uint64_t expected=draw_hash;unsigned triangles=draw_triangles,calls=actual_draw_calls,objects=s->drawn_obj;
    stage_prepared=prepared;memcpy(city_plans,plans,sizeof plans);memcpy(city_plan_views,anchors,sizeof anchors);
    city_plan_view_generation=generation;city_plan_budget=budget;city_plan_owner=owner;city_plan_fresh_batch=NULL;
    selected_mode=hotspot_mode;far_batch_enabled=1;record_reset();actual_draw_calls=0;stage_draw(s,planes,clip,cull);
    if(expected!=draw_hash || triangles!=draw_triangles || objects!=s->drawn_obj) {
        fprintf(stderr,"far mismatch case=%u sector=%u triangles=%u/%u objects=%u/%u hash=%llx/%llx\n",
            cases,sector,triangles,draw_triangles,objects,s->drawn_obj,expected,draw_hash);abort();
    }
    assert(actual_draw_calls<=calls);before_calls+=calls;after_calls+=actual_draw_calls;compared_triangles+=triangles;cases++;
    if(warm)printf("far saved_view sector=%u draws=%u->%u triangles=%u cache_entries=%u bytes=%u full=%u\n",
        sector,calls,actual_draw_calls,triangles,fragment_entries,fragment_used,fragment_full);
}
#ifndef STAGE_FAR_BATCH_MAIN
#define STAGE_FAR_BATCH_MAIN main
#endif
int STAGE_FAR_BATCH_MAIN(int argc,char **argv)
{
    assert(argc>=2);stage_city_plan_mode(1);stage_partial_mode(1);stage_material_order_mode(1);
    ordered_batch_enabled=0;cache_boundaries();ordered_batch_enabled=1;
    char directory[1024],path[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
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
    assert(s.h->n_tex==130 || s.h->n_tex==132 || s.h->n_tex==133 || s.h->n_tex==134 || s.h->n_tex==136 || s.h->n_tex==137);
    assert(stage_mips.count==(s.h->n_tex==132 ? 33u : 33u+(s.h->n_tex-130u)));
    stage_apply_sign_offsets(&s);stage_draw_distance(&s,1500);stage_palette_prepare(&s);
    fragment_cache_bind(&s,far_memory,sizeof far_memory);
    if(argc>2) {
        FILE *f=fopen(argv[2],"r");assert(f);unsigned sector;float eye[3],clip[16];
        while(fscanf(f,"%u %f %f %f",&sector,eye,eye+1,eye+2)==4) {
            for(unsigned k=0;k<16;k++)assert(fscanf(f,"%f",clip+k)==1);
            for(unsigned repeat=0;repeat<5;repeat++)compare_view(&s,sector,eye,clip,0,repeat==4);
            unsigned written=profile.joined_index_bytes;
            compare_view(&s,sector,eye,clip,0,0);assert(profile.joined_index_bytes==written);
#if JGR_GRIND_HOTSPOTS
            for(hotspot_mode=SAVINGS_FAR_BACKING;hotspot_mode<=SAVINGS_FAR_SHOPS64;hotspot_mode++)compare_view(&s,sector,eye,clip,0,0);
            hotspot_mode=0;
#endif
        }
        fclose(f);
    }
    for(unsigned sector=0;sector<source_render.h->sectors;sector++) {
        const StageRenderRecord *r=source_render.record+(sector*7)%source_render.h->records;
        float eye[3]={r->position[0]+30,r->position[1]+18,r->position[2]+40};
        for(unsigned step=0;step<6;step++) {
            float clip[16],planes[6][4],forward[3];
            camera(eye,sector*.41f+step*.23f,clip,planes,forward);
            stage_material_order_mode(step!=2);stage_flat=step==3;
            compare_view(&s,sector,eye,clip,step==4,0);eye[0]+=10;eye[2]-=5;
        }
    }
    assert(after_calls<before_calls);
    printf("far city checks passed: cases=%u triangles=%u draws=%u->%u; exact ordered geometry/materials, cache hits, barriers, overflow and fence lifetime\n",
        cases,compared_triangles,before_calls,after_calls);
    stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
    release_stage_data(&s);free(vram);return 0;
}
