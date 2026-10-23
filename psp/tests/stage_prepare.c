/* Real renderer and asset loader, plus a frozen independent prep oracle. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
#include "stage_prepare_reference.inc"
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
static unsigned checks,draw_checks;
static void compare_prepared(const Stage *s,const StagePreparedDraw *before)
{
    assert(stage_prepared.ready && stage_prepared.pending);
    assert(!memcmp(before->objects,stage_prepared.objects,sizeof before->objects));
    /* A hidden object's unused batch masks may now remain uninitialized
       (-1). Every surviving object's masks and every published cone match. */
    for(unsigned i=0;i<s->h->n_obj && i<STAGE_VISIBILITY_CACHE;i++)if(before->objects[i]>=0) {
        const JgsObj *o=s->obj+i;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<STAGE_VISIBILITY_CACHE;b++)
            assert(before->batches[b]==stage_prepared.batches[b]);
    }
    assert(before->cone_count==stage_prepared.cone_count);
    for(unsigned i=0;i<before->cone_count;i++) {
        const StageOcclusionCone *a=before->cones+i,*b=stage_prepared.cones+i;
        assert(a->count==b->count && a->far_w==b->far_w);
        assert(!memcmp(a->plane,b->plane,a->count*sizeof *a->plane));
        if(plane_occlusion)assert(!memcmp(a->depth,b->depth,sizeof a->depth));
    }
    assert(!memcmp(before->cone_ids,stage_prepared.cone_ids,before->cone_count*sizeof *before->cone_ids));
    assert(before->visible_valid==stage_prepared.visible_valid);
    if(before->visible_valid) {
        assert(before->visible_count==stage_prepared.visible_count);
        assert(!memcmp(before->visible_objects,stage_prepared.visible_objects,before->visible_count*2));
    }
}
static void compare(Stage *s,const float planes[6][4],const float clip[16],int cullmode,int draw)
{
    stage_frame_begin();record_reset();
    __typeof__(source_render) saved_source=source_render;
    __typeof__(visibility_selection) saved_selection=visibility_selection;
    unsigned char records[4096*4];
    if(source_render.owner==s)memcpy(records,source_render.choice,source_render.h->records*4);
    int backoff=occlusion_backoff;unsigned idle=occlusion_idle_searches;
    float backoff_eye[3];memcpy(backoff_eye,occlusion_backoff_eye,12);
    stage_prepare_draw_reference(s,planes,clip,cullmode);
    StagePreparedDraw old=stage_prepared;
    __typeof__(visibility_selection) expected_selection=visibility_selection;
    int expected_previous=source_render.previous_special;
    uint64_t hash=0;unsigned tris=0;
    if(draw){stage_draw(s,planes,clip,cullmode);hash=draw_hash;tris=draw_triangles;}
    /* Each implementation sees exactly the same camera, source-selection
       transaction and prior occluder candidate history. */
    stage_prepared.pending=0;stage_prepared_forget();record_reset();
    source_render=saved_source;visibility_selection=saved_selection;
    if(source_render.owner==s)memcpy(source_render.choice,records,source_render.h->records*4);
    occlusion_backoff=backoff;occlusion_idle_searches=idle;memcpy(occlusion_backoff_eye,backoff_eye,12);
    stage_prepare_draw(s,planes,clip,cullmode);compare_prepared(s,&old);
    assert(!memcmp(&visibility_selection,&expected_selection,sizeof expected_selection));
    assert(source_render.previous_special==expected_previous);
    if(draw){stage_draw(s,planes,clip,cullmode);assert(hash==draw_hash && tris==draw_triangles);draw_checks++;}
    else stage_prepared.pending=0; /* consume this frame's transition coverage */
    checks++;
}
static void view_matrix(const float eye[3],float yaw,float clip[16],float planes[6][4],float forward[3])
{
    float c=cosf(yaw),s=sinf(yaw),view[16]={c,0,-s,0,0,1,0,0,-s,0,-c,0,0,0,0,1};
    forward[0]=s;forward[1]=0;forward[2]=c;
    for(unsigned r=0;r<3;r++)view[r*4+3]=-(view[r*4]*eye[0]+view[r*4+1]*eye[1]+view[r*4+2]*eye[2]);
    float projection[16]={0};projection[0]=1.3f;projection[5]=2.3f;
    projection[10]=-6005.f/5995.f;projection[11]=-60000.f/5995.f;projection[14]=-1;
    for(unsigned r=0;r<4;r++)for(unsigned col=0;col<4;col++) {
        clip[r*4+col]=0;for(unsigned k=0;k<4;k++)clip[r*4+col]+=projection[r*4+k]*view[k*4+col];
    }
    float guard[6][4];clip_planes(clip,planes,guard);
}
static void synthetic_checks(void)
{
    unsigned char pixel=0;JgsHeader h={.n_obj=1100,.n_batch=2200};
    JgsObj *objects=calloc(h.n_obj,sizeof *objects);JgsBatch *batches=calloc(h.n_batch,sizeof *batches);
    StageBatchBound *bounds=calloc(h.n_batch,sizeof *bounds);assert(objects && batches && bounds);
    Stage s={.base=&pixel,.h=&h,.obj=objects,.batch=batches,.batch_bounds=bounds,.sky_explicit=1};
    StageVisibilityHeader *vh=(void *)visibility_arena;*vh=(StageVisibilityHeader){.objects=h.n_obj};
    StageBox *boxes=(void *)(vh+1);
    for(unsigned i=0;i<h.n_obj;i++) {
        objects[i]=(JgsObj){.cz=100,.r=5,.first_batch=i*2,.n_batch=2};
        boxes[i]=(StageBox){.center={0,0,100},.extent={1,1,1}};
        bounds[i*2]=bounds[i*2+1]=(StageBatchBound){.cz=100,.r=2};
    }
    float clip[16],planes[6][4],forward[3];view_matrix((float[3]){0},0,clip,planes,forward);
    visibility_owner=s.base;visibility_early_boxes=1;
    compare(&s,planes,clip,0,0);assert(prep_profile.survivor_fallbacks);
    /* Whole sphere intersects, but the tighter box is outside. */
    objects[3].cx=100;objects[3].r=50;boxes[3].center[0]=100;
    compare(&s,planes,clip,0,0);assert(prep_profile.early_rejected && prep_profile.avoided_batches);
    for(unsigned i=10;i<h.n_obj;i++)objects[i].cz=-100;
    compare(&s,planes,clip,0,0);assert(stage_prepared.visible_valid);
    visibility_enabled=0;compare(&s,planes,clip,0,0);visibility_enabled=1;
    visibility_owner=NULL;compare(&s,planes,clip,0,0);visibility_owner=s.base;
    compare(&s,planes,clip,1,0);compare(&s,planes,clip,2,0);
    visibility_early_boxes=0;objects[3].first_batch=0;compare(&s,planes,clip,0,0);
    visibility_owner=NULL;stage_prepared_forget();free(bounds);free(batches);free(objects);
}
static void load_numeric(const char *directory,const char *name,void *out,unsigned bytes)
{
    char path[1024];snprintf(path,sizeof path,"%s/%s",directory,name);FILE *f=fopen(path,"rb");assert(f);
    assert(!fseek(f,48,SEEK_SET) && fread(out,1,bytes,f)==bytes);fclose(f);
}
static void real_checks(const char *path)
{
    Stage s={0};load(&s,path);s.sky_explicit=1;
    char side[1024];assert(strlen(path)<sizeof side);strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");
    assert(!stage_render_load(&s,side));strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));
    unsigned initial=checks,initial_draws=draw_checks;
    StagePrepareProfile before=prep_profile;
    for(unsigned sector=0;sector<source_render.h->sectors;sector++)for(unsigned frame=0;frame<4;frame++) {
        stage_render_sector(&s,sector);
        const StageRenderRecord *record=source_render.record+(sector*7)%source_render.h->records;
        float eye[3]={record->position[0]+30,record->position[1]+18,record->position[2]+40};
        if(source_render.h->stage==1 && sector==24){eye[0]=994.62f;eye[1]=20;eye[2]=1518.06f;}
        float clip[16],planes[6][4],forward[3];view_matrix(eye,sector*.41f+frame*.025f,clip,planes,forward);
        stage_render_view(&s,eye,forward,1.f/1.3f,NULL);
        /* Exercise one-draw special coverage, missing sectors, background,
           water ownership, hidden/reacting props and source diagnostic modes. */
        source_render.special=source_render.h->stage==1 && sector%11==0 && frame==0;
        source_render.background_visible=frame!=2;
        source_render.water_bound=source_render.h->stage==2;source_render.water_mask=frame;
        if(frame==2)source_render.sector=-1;
        if(frame==3)source_render.prop_hidden[(sector*13)%source_render.h->records]=1;
        if(frame==1)stage_set_source_rendering(0,0,0);
        compare(&s,planes,clip,frame==3 ? (sector%3):0,sector%9==0);
        stage_set_source_rendering(1,1,1);
        if(frame==3)memset(source_render.prop_hidden,0,source_render.h->records);
        /* Repeated view without a sector change must reuse membership. */
        if(frame==0)compare(&s,planes,clip,0,0);
    }
    printf("city stage=%u objects=%u cases=%u draw_comparisons=%u early_rejects=%u avoided_batches=%u source_hits=%u source_fallbacks=%u survivor_fallbacks=%u\n",
        source_render.h->stage,s.h->n_obj,checks-initial,draw_checks-initial_draws,
        prep_profile.early_rejected-before.early_rejected,prep_profile.avoided_batches-before.avoided_batches,
        prep_profile.source_hits-before.source_hits,prep_profile.source_fallbacks-before.source_fallbacks,
        prep_profile.survivor_fallbacks-before.survivor_fallbacks);
    forget_textures(&s);free(s.object_passes);free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    assert(!source_objects.ready);
}
int main(int argc,char **argv)
{
    synthetic_checks();
    if(argc>1) {
        char directory[1024];assert(strlen(argv[1])<sizeof directory);strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
        load_numeric(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
        load_numeric(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
        load_numeric(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
        for(int i=1;i<argc;i++)real_checks(argv[i]);
        assert(prep_profile.source_hits && prep_profile.source_fallbacks);
    }
    printf("city prep output/masks/order/occlusion checks passed: cases=%u drawn=%u\n",checks,draw_checks);return 0;
}
