/* Real renderer and asset loader, plus a frozen independent prep oracle. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
#include "stage_prepare_reference.inc"
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
static unsigned checks,draw_checks;
static unsigned refined_batches,cleared_planes,skipped_guards,list_checks,list_fallbacks;
static unsigned triangles_before,triangles_after;
static void record_city_tail(void)
{
    record_bytes(&gu,sizeof gu);record_bytes(gu_alpha,sizeof gu_alpha);
    record_bytes(&gu_depthoffset,sizeof gu_depthoffset);record_bytes(gu_matrices,sizeof gu_matrices);
    record_bytes(gu_uv_offset,sizeof gu_uv_offset);record_bytes(gu_clut_mode,sizeof gu_clut_mode);
    record_bytes(&gu_clut,sizeof gu_clut);record_bytes(&gu_clut_blocks,sizeof gu_clut_blocks);
}
/* Prove each removed plane against the actual installed vertices, including
   world transforms for JGI instances. A changed submission is safe only if
   every vertex stays on the GE-safe side of every removed plane. */
static void check_refinement(const Stage *s,const StagePreparedDraw *before)
{
    for(unsigned i=0;i<s->h->n_obj && i<STAGE_VISIBILITY_CACHE;i++) {
        int old=before->masks[i],now=stage_prepared.masks[i];
        assert((old<0)==(now<0));if(old<0)continue;
        assert(!(now&~old));
        const JgsObj *o=s->obj+i;const StageInstance *instance=stage_object_instance(s,i);
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<stage_prepared.batch_capacity;b++) {
            int previous=before->masks[stage_object_mask_capacity(before)+b],next=stage_batch_masks()[b];
            assert((previous<0)==(next<0));if(previous<0)continue;
            assert(!(next&~previous));
            unsigned removed=((unsigned)previous&~next)|((unsigned)old&~now);
            if(!removed)continue;
            refined_batches++;
            const JgsBatch *batch=s->batch+b;const JgsVert *vertices=stage_batch_vertices(s,batch);
            for(unsigned p=0;p<6;p++)if(removed&(1u<<p)) {
                cleared_planes++;
                for(unsigned v=0;v<batch->n_vert;v++) {
                    float point[3];stage_instance_point(instance,vertices+v,point);
                    const float *q=stage_prepared.guard[p];
                    float d=q[0]*point[0]+q[1]*point[1]+q[2]*point[2]+q[3];
                    assert(isfinite(d) && d>=0);
                }
            }
        }
    }
}
static void compare_prepared(const Stage *s,const StagePreparedDraw *before)
{
    assert(stage_prepared.ready && stage_prepared.pending);
    assert(!memcmp(before->masks,stage_prepared.masks,stage_object_mask_capacity(before)));
    /* A hidden object's unused batch masks may now remain uninitialized
       (-1). Every surviving object's masks and every published cone match. */
    for(unsigned i=0;i<s->h->n_obj && i<STAGE_VISIBILITY_CACHE;i++)if(before->masks[i]>=0) {
        const JgsObj *o=s->obj+i;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<stage_prepared.batch_capacity;b++)
            assert(before->masks[stage_object_mask_capacity(before)+b]==stage_batch_masks()[b]);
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
    StagePreparedDraw unrefined=stage_prepared;
    if(draw) {
        unsigned before=profile.tested_triangles;
        stage_draw(s,planes,clip,cullmode);triangles_before+=profile.tested_triangles-before;
        stage_prepared=unrefined;record_reset();
    }
    stage_finish_guard_masks(s);check_refinement(s,&unrefined);
    StagePreparedDraw old=stage_prepared;
    __typeof__(visibility_selection) expected_selection=visibility_selection;
    int expected_previous=source_render.previous_special;
    uint64_t hash=0;unsigned tris=0;
    if(draw){unsigned before=profile.tested_triangles;
        stage_draw(s,planes,clip,cullmode);record_city_tail();hash=draw_hash;tris=draw_triangles;
        triangles_after+=profile.tested_triangles-before;}
    /* Each implementation sees exactly the same camera, source-selection
       transaction and prior occluder candidate history. */
    stage_prepared.pending=0;stage_prepared_forget();record_reset();
    source_render=saved_source;visibility_selection=saved_selection;
    if(source_render.owner==s)memcpy(source_render.choice,records,source_render.h->records*4);
    occlusion_backoff=backoff;occlusion_idle_searches=idle;memcpy(occlusion_backoff_eye,backoff_eye,12);
    stage_prepare_draw(s,planes,clip,cullmode);compare_prepared(s,&old);
    for(unsigned i=0;i<s->h->n_obj && i<STAGE_VISIBILITY_CACHE;i++) {
        const JgsObj *o=s->obj+i;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<stage_prepared.batch_capacity;b++)
            if(stage_batch_masks()[b]>=0 && (stage_batch_masks()[b]&STAGE_GUARD_PENDING)) {
                assert(stage_prepared.masks[i]<0);skipped_guards++;
            }
    }
    if(stage_prepared.draw_valid)list_checks++;else list_fallbacks++;
    assert(!memcmp(&visibility_selection,&expected_selection,sizeof expected_selection));
    assert(source_render.previous_special==expected_previous);
    if(draw){stage_draw(s,planes,clip,cullmode);record_city_tail();assert(hash==draw_hash && tris==draw_triangles);draw_checks++;}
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
static void guard_box_checks(void)
{
    float planes[6][4]={{1,0,0,1000},{-1,0,0,1000},{0,1,0,1000},{0,-1,0,1000},{0,0,1,-5},{0,0,-1,6000}};
    /* A thin road is entirely past the near plane despite a crossing sphere. */
    float center[3]={0,0,20},extent[3]={100,1,1};
    assert(stage_guard_box_inside(planes,center,extent,16)==0);
    center[2]=6.05f;assert(stage_guard_box_inside(planes,center,extent,16)==16);
    center[2]=NAN;assert(stage_guard_box_inside(planes,center,extent,63)==63);
    center[2]=20;extent[0]=INFINITY;assert(stage_guard_box_inside(planes,center,extent,63)==63);
    extent[0]=-1;assert(stage_guard_box_inside(planes,center,extent,63)==63);
    unsigned seed=12345;
    for(unsigned test=0;test<4000;test++) {
        for(unsigned k=0;k<3;k++) {
            seed=seed*1664525u+1013904223u;center[k]=(int)(seed>>8)%200000-100000;
            seed=seed*1664525u+1013904223u;extent[k]=(seed>>16)*.015f;
        }
        for(unsigned p=0;p<6;p++) {
            for(unsigned k=0;k<4;k++){seed=seed*1664525u+1013904223u;planes[p][k]=((int)(seed>>16)-32768)*.0001f;}
            planes[p][3]*=100000;
        }
        unsigned result=stage_guard_box_inside(planes,center,extent,63);
        for(unsigned p=0;p<6;p++)if(!(result&(1u<<p)))for(unsigned corner=0;corner<8;corner++) {
            double distance=planes[p][3];
            for(unsigned k=0;k<3;k++)distance+=(double)planes[p][k]*(center[k]+((corner&(1u<<k)) ? (double)extent[k]:-(double)extent[k]));
            assert(distance>0);
        }
    }
}
static void draw_list_checks(void)
{
    unsigned char pixels[2048]={0},decals[513];memset(decals,0x88,sizeof decals);
    JgsHeader h={.n_tex=1,.n_obj=1,.n_batch=4097,.n_vert=3,.n_idx=3};
    JgsTex tex={.w=32,.h=32,.off_pix=1024};unsigned short indices[3]={0,1,2};
    JgsVert vertices[3]={{.x=-1,.y=-1,.z=100},{.x=1,.y=-1,.z=100},{.y=1,.z=100}};
    JgsObj objects[2]={{.cz=100,.r=2,.n_batch=4097},{.cz=100,.r=120,.n_batch=1}};
    JgsBatch *batches=calloc(h.n_batch,sizeof *batches);assert(batches);
    for(unsigned b=0;b<h.n_batch;b++)batches[b]=(JgsBatch){.n_vert=3,.n_idx=b%9 ? 3:0,
        .flags=(b&1 ? JGS_B_ALPHA:0)|(b%3 ? 0:JGS_B_NOTEX)};
    Stage s={.base=pixels,.h=&h,.tex=&tex,.obj=objects,.batch=batches,.vert=vertices,.idx=indices,.sky_explicit=1};
    stage_prepare_object_passes(&s);prepare_batch_bounds(&s);stage_decal_bits=decals;
    float clip[16],planes[6][4],forward[3];view_matrix((float[3]){0},0,clip,planes,forward);
    const unsigned sizes[]={0,1,1023,1024,1025,4097};
    for(unsigned k=0;k<sizeof sizes/sizeof *sizes;k++) {
        h.n_batch=objects[0].n_batch=sizes[k];compare(&s,planes,clip,0,1);
        assert(stage_prepared.draw_valid==(sizes[k]<=STAGE_DRAW_ENTRIES));
        if(stage_prepared.draw_valid)assert(stage_prepared.draw_count[0]+stage_prepared.draw_count[1]==sizes[k]);
    }
    /* The former boundary now lies inside the batch mask span. */
    assert(stage_prepared.batch_capacity==4097);
    objects[0].first_batch=4095;objects[0].n_batch=2;objects[0].r=120;
    compare(&s,planes,clip,0,1);assert(stage_prepared.draw_valid);
    assert(stage_prepared.draw_count[0]+stage_prepared.draw_count[1]==2);
    assert(stage_batch_masks()[4095]>=0 && stage_batch_masks()[4096]>=0);
    /* A bank requiring more than the shared space retains both old limits.
       Exercise the exact-fit and one-byte-over cases without rendering. */
    h.n_obj=4095;stage_reset_masks(&s);
    assert(stage_object_mask_capacity(&stage_prepared)==4095 && stage_prepared.batch_capacity==4097);
    h.n_obj=4096;stage_reset_masks(&s);
    assert(stage_object_mask_capacity(&stage_prepared)==4096 && stage_prepared.batch_capacity==4096);
    h.n_obj=1;objects[0].first_batch=0;objects[0].r=2;
    h.n_batch=objects[0].n_batch=3;stage_visible_list_mode(0);compare(&s,planes,clip,0,1);
    assert(!stage_prepared.draw_valid);stage_visible_list_mode(1);
    /* Untrusted/shared ranges retain each object's own guard fallback. */
    free(s.object_passes);s.object_passes=NULL;h.n_obj=2;compare(&s,planes,clip,0,1);
    stage_decal_bits=NULL;stage_prepared_forget();free(s.batch_bounds);free(batches);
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
    if(source_render.h->stage==1) {
        /* Logged tree-area eye/heading, with this fixture's fixed FOV and
           level pitch. Work counts are not a replay of PSP frame timings. */
        const float eye[3]={959.64f,20,1603.22f};float clip[16],planes[6][4],forward[3];
        stage_render_sector(&s,24);source_render.special=0;source_render.previous_special=0;
        source_render.background_visible=1;memset(source_render.prop_hidden,0,source_render.h->records);
        view_matrix(eye,atan2f(.8392f,-.5358f),clip,planes,forward);
        stage_render_view(&s,eye,forward,1.f/1.3f,NULL);
        unsigned before=triangles_before,after=triangles_after;
        compare(&s,planes,clip,0,1);
        printf("tree fixture objects=%u opaque=%u alpha=%u list=%u tested_triangles=%u/%u\n",
            stage_prepared.visible_count,stage_prepared.draw_count[0],stage_prepared.draw_count[1],stage_prepared.draw_valid,
            triangles_after-after,triangles_before-before);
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
    synthetic_checks();guard_box_checks();draw_list_checks();
    if(argc>1) {
        char directory[1024];assert(strlen(argv[1])<sizeof directory);strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
        load_numeric(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
        load_numeric(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
        load_numeric(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
        for(int i=1;i<argc;i++)real_checks(argv[i]);
        assert(prep_profile.source_hits && prep_profile.source_fallbacks);
        assert(refined_batches && cleared_planes && skipped_guards && list_checks && list_fallbacks);
        assert(triangles_after<triangles_before);
    }
    printf("city prep output/masks/order/occlusion checks passed: cases=%u drawn=%u refined_batches=%u cleared_planes=%u hidden_guard_skips=%u lists=%u fallbacks=%u tested_triangles=%u/%u\n",
        checks,draw_checks,refined_batches,cleared_planes,skipped_guards,list_checks,list_fallbacks,triangles_after,triangles_before);return 0;
}
