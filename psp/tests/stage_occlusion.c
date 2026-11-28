/* Compare complete preparation, live cones and rendered geometry against
   the frozen pre-cleanup implementation, using identical camera histories. */
#include <fenv.h>
typedef struct {unsigned gate_objects,batch_reads,depth_objects;} OcclusionWork;
static OcclusionWork work,before_total,after_total;
#define STAGE_DISTANCE_NO_MAIN
#include "stage_distance.c"
#include "stage_occlusion_oracle.inc"
static unsigned occlusion_cases,occlusion_draws,reused_cases,fresh_cases,reused_depth_cases;

static void match_prepared(const StagePreparedDraw *old)
{
    assert(stage_prepared.ready && stage_prepared.pending);
    assert(!memcmp(old->masks,stage_prepared.masks,sizeof old->masks));
    assert(old->batch_capacity==stage_prepared.batch_capacity);
    assert(old->cone_count==stage_prepared.cone_count);
    for(unsigned i=0;i<old->cone_count;i++) {
        const StageOcclusionCone *a=old->cones+i,*b=stage_prepared.cones+i;
        assert(a->count==b->count && a->far_w==b->far_w);
        assert(!memcmp(a->plane,b->plane,a->count*sizeof *a->plane));
        if(plane_occlusion)assert(!memcmp(a->depth,b->depth,sizeof a->depth));
    }
    assert(!memcmp(old->cone_ids,stage_prepared.cone_ids,old->cone_count*sizeof *old->cone_ids));
    assert(old->visible_valid==stage_prepared.visible_valid && old->visible_count==stage_prepared.visible_count);
    assert(!memcmp(old->visible_objects,stage_prepared.visible_objects,old->visible_count*2));
    assert(old->draw_valid==stage_prepared.draw_valid);
    for(unsigned pass=0;pass<2;pass++) {
        assert(old->draw_count[pass]==stage_prepared.draw_count[pass]);
        unsigned start=pass ? STAGE_DRAW_ENTRIES-old->draw_count[1]:0;
        assert(!memcmp(old->draw+start,stage_prepared.draw+start,old->draw_count[pass]*sizeof *old->draw));
    }
}
static uint64_t draw_prepared(Stage *s,const float planes[6][4],const float clip[16])
{
    record_reset();stage_draw(s,planes,clip,0);
    record_bytes(&gu,sizeof gu);record_bytes(gu_alpha,sizeof gu_alpha);
    record_bytes(&gu_depthoffset,sizeof gu_depthoffset);record_bytes(gu_matrices,sizeof gu_matrices);
    record_bytes(gu_uv_offset,sizeof gu_uv_offset);record_bytes(gu_clut_mode,sizeof gu_clut_mode);
    record_bytes(&gu_clut,sizeof gu_clut);record_bytes(&gu_clut_blocks,sizeof gu_clut_blocks);
    return draw_hash;
}
static void compare_occlusion(Stage *s,const float planes[6][4],const float clip[16],int draw,const char *label)
{
    __typeof__(source_render) saved_source=source_render;
    __typeof__(visibility_selection) saved_selection=visibility_selection;
    unsigned char records[4096*4];
    if(source_render.owner==s)memcpy(records,source_render.choice,source_render.h->records*4);
    int backoff=occlusion_backoff;unsigned idle=occlusion_idle_searches;
    float backoff_eye[3];memcpy(backoff_eye,occlusion_backoff_eye,12);
    stage_frame_begin();work=(OcclusionWork){0};
    unsigned searches=profile.occlusion_searches;
    stage_prepare_draw_occlusion_reference(s,planes,clip,0);
    int reused=profile.occlusion_searches==searches && saved_selection.valid;
    if(profile.occlusion_searches!=searches)fresh_cases++;else if(reused)reused_cases++;
    StagePreparedDraw expected=stage_prepared;OcclusionWork before=work;
    __typeof__(visibility_selection) expected_selection=visibility_selection;
    int expected_backoff=occlusion_backoff;unsigned expected_idle=occlusion_idle_searches;
    float expected_eye[3];memcpy(expected_eye,occlusion_backoff_eye,12);
    int expected_special=source_render.previous_special;
    uint64_t hash=0;unsigned triangles=0,draws=0;
    if(draw){hash=draw_prepared(s,planes,clip);triangles=draw_triangles;draws=draw_calls;}
    source_render=saved_source;visibility_selection=saved_selection;
    if(source_render.owner==s)memcpy(source_render.choice,records,source_render.h->records*4);
    occlusion_backoff=backoff;occlusion_idle_searches=idle;memcpy(occlusion_backoff_eye,backoff_eye,12);
    stage_frame_begin();work=(OcclusionWork){0};stage_prepare_draw(s,planes,clip,0);
    match_prepared(&expected);
    assert(!memcmp(&expected_selection,&visibility_selection,sizeof expected_selection));
    assert(expected_backoff==occlusion_backoff && expected_idle==occlusion_idle_searches);
    assert(!memcmp(expected_eye,occlusion_backoff_eye,12));
    assert(expected_special==source_render.previous_special);
    assert(work.gate_objects<=before.gate_objects && work.batch_reads<=before.batch_reads);
    assert(work.depth_objects<=before.depth_objects);
    if(reused && work.depth_objects)reused_depth_cases++;
    before_total.gate_objects+=before.gate_objects;before_total.batch_reads+=before.batch_reads;before_total.depth_objects+=before.depth_objects;
    after_total.gate_objects+=work.gate_objects;after_total.batch_reads+=work.batch_reads;after_total.depth_objects+=work.depth_objects;
    if(label)printf("saved_view=%s gate_objects=%u->%u batch_reads=%u->%u object_depths=%u->%u\n",
        label,before.gate_objects,work.gate_objects,before.batch_reads,work.batch_reads,before.depth_objects,work.depth_objects);
    if(draw){assert(hash==draw_prepared(s,planes,clip));assert(triangles==draw_triangles && draws==draw_calls);occlusion_draws++;}
    else stage_prepared.pending=0;
    occlusion_cases++;
}
static void unbounded_batch_checks(void)
{
    unsigned char owner;
    JgsHeader h={.n_obj=1,.n_batch=3,.n_vert=3,.n_idx=6};
    JgsObj object={.n_batch=3};
    /* Zero-face batch, normal triangle, then a triangle with an invalid index. */
    JgsBatch batches[3]={{0},{.n_vert=3,.n_idx=3},{.n_vert=3,.n_idx=3,.idx_off=3}};
    JgsVert vertices[3]={{.x=-1,.y=139,.z=730},{.x=1,.y=139,.z=730},{.y=141,.z=730}};
    unsigned short indices[6]={0,1,2,0,1,3},instance_id=0;
    StageInstance instance={.matrix={1,0,0,2,0,1,0,0,0,0,1,0}};
    Stage s={.base=&owner,.h=&h,.obj=&object,.batch=batches,.vert=vertices,.idx=indices,
             .object_instance=&instance_id,.instances=&instance};
    const float sides[6][4]={{1,0,0,16},{-1,0,0,16},{0,1,0,200},{0,-1,0,200}};
    ClipMathPlanes packed;clip_math_prepare(&packed,sides);
    StageOcclusionCone cone={.count=5,.depth={0,0,1,-700}};
    /* Clip-space W recovered from the physical PSP after finishing the
       seventh stroke on Grind Square spot 21. Its X coefficient is zero. */
    float clip[16]={[13]=-.0926233754f,[14]=.995701313f,[15]=-629.986328125f};
    for(instance_id=0;instance_id<=1;instance_id++) {
        feclearexcept(FE_INVALID);
        prepare_batch_bounds(&s);
        assert(!(fetestexcept(FE_INVALID)));
        assert(isinf(s.batch_bounds[0].r) && isinf(s.batch_bounds[2].r));
        assert(s.batch_bounds[1].cx==(instance_id ? 2.f:0.f));
        visibility_owner=s.base;visibility_prepare_batches(&s);
        assert(visibility_batch_count==3);
        for(unsigned sign=0;sign<2;sign++) {
            clip[12]=sign ? -0.f:0.f;
            feclearexcept(FE_INVALID);
            assert(!visibility_batch_hidden(&s,0,&cone,&packed,clip,-16.f));
            assert(!visibility_batch_hidden(&s,2,&cone,&packed,clip,-16.f));
            assert(!(fetestexcept(FE_INVALID)));
            assert(visibility_batch_hidden(&s,1,&cone,&packed,clip,-16.f));
            cone.depth[3]=-800;
            assert(!visibility_batch_hidden(&s,1,&cone,&packed,clip,-16.f));
            cone.depth[3]=-700;
        }
        stage_visibility_forget(&s);free(s.batch_bounds);
    }
}

static void threshold_checks(void)
{
    unsigned char pixel=0;JgsHeader h={.n_obj=3,.n_batch=302};
    JgsObj objects[3]={0};JgsBatch batches[302]={0};
    Stage s={.base=&pixel,.h=&h,.obj=objects,.batch=batches,.sky_explicit=1};
    memset(visibility_arena,0,sizeof visibility_arena);
    StageVisibilityHeader *vh=(void *)visibility_arena;
    *vh=(StageVisibilityHeader){.objects=3,.grid_w=1,.grid_h=1,.groups=1};
    StageBox *boxes=(void *)(vh+1);
    unsigned short *grid=(void *)(boxes+3);for(unsigned i=0;i<64;i++)grid[i]=65535;
    StageVisibilityGroup *group=(void *)(grid+64);*group=(StageVisibilityGroup){.center={0,0,100},.radius=5,.count=3};
    unsigned short *members=(void *)(group+1);members[0]=0;members[1]=1;members[2]=2;
    for(unsigned i=0;i<3;i++) {
        objects[i]=(JgsObj){.cz=100,.r=5};
        boxes[i]=(StageBox){.center={0,0,100},.extent={1,1,1}};
    }
    /* This box must still be rejected after the gate opens when early box
       rejection is unavailable; its deliberately loose sphere survives. */
    boxes[2].center[0]=1000;
    visibility_owner=s.base;visibility_enabled=1;
    float clip[16],planes[6][4],f[3];camera((float[3]){0},0,clip,planes,f);
    const unsigned sizes[]={0,1,63,64,65,299,300,301};
    const unsigned indices[]={0,12287,12288,12289};
    for(unsigned early=0;early<2;early++)for(unsigned mode=0;mode<2;mode++)
        for(unsigned k=0;k<sizeof sizes/sizeof *sizes;k++)for(unsigned t=0;t<4;t++) {
            visibility_early_boxes=early;geometry_occlusion=mode;
            objects[0].n_batch=sizes[k];batches[0].n_idx=indices[t];
            visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
            compare_occlusion(&s,planes,clip,0,NULL);assert(stage_prepared.masks[2]<0);
        }
    visibility_owner=NULL;stage_prepared_forget();geometry_occlusion=1;
}
static void city_checks(const char *path)
{
    Stage s={0};load(&s,path);s.sky_explicit=1;
    char side[1024];strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
    strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));
    if(source_render.h->stage==1)for(unsigned v=0;v<sizeof saved_views/sizeof *saved_views;v++) {
        const SavedView *view=saved_views+v;float planes[6][4],guard[6][4];clip_planes(view->clip,planes,guard);
        float tangent=sqrtf((view->clip[12]*view->clip[12]+view->clip[13]*view->clip[13]+view->clip[14]*view->clip[14])/
                           (view->clip[0]*view->clip[0]+view->clip[1]*view->clip[1]+view->clip[2]*view->clip[2]));
        stage_render_sector(&s,view->sector);stage_render_view(&s,view->eye,view->forward,tangent,NULL);
        stage_draw_distance(&s,1200);visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
        compare_occlusion(&s,planes,view->clip,1,NULL);
        compare_occlusion(&s,planes,view->clip,1,view->name);
    }
    for(unsigned sector=0;sector<source_render.h->sectors;sector+=2)for(unsigned frame=0;frame<6;frame++) {
        if(!frame){visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;}
        stage_render_sector(&s,sector);
        const StageRenderRecord *r=source_render.record+(sector*7)%source_render.h->records;
        float eye[3]={r->position[0]+30+frame*2+(frame>=4?40:0),r->position[1]+18,r->position[2]+40};
        float clip[16],planes[6][4],f[3];camera(eye,sector*.41f+frame*.002f+(frame==5?.2f:0),clip,planes,f);
        stage_render_view(&s,eye,f,1.f/1.3f,NULL);
        stage_draw_distance(&s,sector%4 ? 1200:0);
        geometry_occlusion=sector%6!=0;plane_occlusion=sector%8!=0;
        visibility_early_boxes=sector%10!=0;
        compare_occlusion(&s,planes,clip,sector%8==0,NULL);
    }
    printf("city stage=%u cases=%u\n",source_render.h->stage,occlusion_cases);
    forget_textures(&s);free(s.object_passes);free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    geometry_occlusion=plane_occlusion=1;
}
int main(int argc,char **argv)
{
    unbounded_batch_checks();
    threshold_checks();
    if(argc>1) {
        char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
        load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
        load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
        load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
        for(int i=1;i<argc;i++)city_checks(argv[i]);
        assert(reused_cases && fresh_cases && reused_depth_cases && after_total.batch_reads<before_total.batch_reads && after_total.depth_objects<before_total.depth_objects);
    }
    printf("occlusion work checks passed: cases=%u draws=%u reused=%u fresh=%u live_reused_depth_cases=%u gate_objects=%u->%u batch_reads=%u->%u object_depths=%u->%u\n",
        occlusion_cases,occlusion_draws,reused_cases,fresh_cases,reused_depth_cases,before_total.gate_objects,after_total.gate_objects,
        before_total.batch_reads,after_total.batch_reads,before_total.depth_objects,after_total.depth_objects);
}
