/* Production renderer with real stage banks and saved slow/fast cameras.
   Independently prove that every distance-rejected vertex is beyond 1200. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
#include "distance_views.inc"
static unsigned distance_cases,proved_vertices,removed_batches,inside_vertices,inside_batches,parent_views;
static void camera(const float eye[3],float yaw,float clip[16],float planes[6][4],float forward[3])
{
    float c=cosf(yaw),s=sinf(yaw),view[16]={c,0,-s,0,0,1,0,0,-s,0,-c,0,0,0,0,1};
    forward[0]=s;forward[1]=0;forward[2]=c;
    for(unsigned r=0;r<3;r++)view[r*4+3]=-(view[r*4]*eye[0]+view[r*4+1]*eye[1]+view[r*4+2]*eye[2]);
    float p[16]={0};p[0]=1.3f;p[5]=2.3f;p[10]=-6005.f/5995.f;p[11]=-60000.f/5995.f;p[14]=-1;
    for(unsigned r=0;r<4;r++)for(unsigned k=0;k<4;k++){clip[r*4+k]=0;for(unsigned j=0;j<4;j++)clip[r*4+k]+=p[r*4+j]*view[j*4+k];}
    float guard[6][4];clip_planes(clip,planes,guard);
}
static void boundaries(void)
{
    unsigned char pixel=0;Stage s={.base=&pixel};float clip[16],planes[6][4],f[3];
    camera((float[3]){0},0,clip,planes,f);
    for(int stage=1;stage<=6;stage++){
        stage_draw_distance(&s,stage_gameplay_forward_limit(stage));stage_distance_prepare(&s,clip);
        assert(stage_distance_active(&s)==(stage!=6));
        if(stage!=6)assert(s.draw_forward_limit==1500.f);
    }
    stage_draw_distance(&s,1200);camera((float[3]){0},0,clip,planes,f);stage_distance_prepare(&s,clip);
    assert(!stage_distance_bound((float[3]){0,0,1200},0,NULL));
    assert(!stage_distance_bound((float[3]){0,0,1300},100,NULL));
    assert(stage_distance_bound((float[3]){0,0,1301},100,NULL));
    assert(!stage_distance_bound((float[3]){0,0,2000},1000,(float[3]){2,3,900}));
    assert(stage_distance_bound((float[3]){0,0,2000},1000,(float[3]){2,3,700}));
    assert(!stage_distance_bound((float[3]){0,0,2000},NAN,NULL));
    assert(!stage_distance_bound((float[3]){NAN,0,2000},1,NULL));
    assert(!stage_distance_bound((float[3]){0,0,2000},1,(float[3]){1,INFINITY,1}));
    assert(!stage_distance_bound((float[3]){0,0,2000},1,(float[3]){1,-1,1}));
    assert(stage_distance_bound_result((float[3]){0,0,1000},100,(float[3]){20,30,100},1)<0);
    assert(stage_distance_bound_result((float[3]){0,0,1100},100,(float[3]){20,30,100},1)==0);
    assert(stage_distance_bound_result((float[3]){0,0,1199.99f},0,NULL,1)==0);
    assert(stage_distance_bound_result((float[3]){0,0,1200.01f},0,NULL,1)==0);
    assert(stage_distance_bound_result((float[3]){0,0,2000},NAN,NULL,1)==0);
    assert(stage_distance_bound_result((float[3]){NAN,0,1000},1,NULL,1)==0);
    assert(stage_distance_bound_result((float[3]){0,0,1000},1,(float[3]){1,INFINITY,1},1)==0);
    assert(stage_distance_bound_result((float[3]){0,0,1000},1,(float[3]){1,-1,1},1)==0);
    float patch[4][3]={{-10,0,1000},{10,0,1000},{10,10,1000},{-10,10,1000}};
    assert(stage_distance_surface(&s,patch,4));patch[2][2]=1201;assert(!stage_distance_surface(&s,patch,4));
    stage_draw_distance(&s,0);assert(stage_distance_surface(&s,patch,4));
    stage_draw_distance(&s,1200);clip[12]=clip[13]=clip[14]=0;stage_distance_prepare(&s,clip);assert(!stage_distance_active(&s));
    /* Translation, rotation and scaled projection W cannot change units. */
    camera((float[3]){100,20,300},1.5707963268f,clip,planes,f);
    for(unsigned k=0;k<16;k++)clip[k]*=7;stage_distance_prepare(&s,clip);
    assert(!stage_distance_bound((float[3]){1300,20,300},1,NULL));
    assert(stage_distance_bound((float[3]){1400,20,300},1,NULL));
    distance_cases+=15;
}
static uint64_t render(Stage *s,const float planes[6][4],const float clip[16],int list)
{
    stage_visible_list_mode(list);stage_frame_begin();record_reset();
    stage_draw(s,planes,clip,0);return draw_hash;
}
static void synthetic(void)
{
    unsigned char pixel=0;JgsHeader h={.n_obj=1,.n_batch=4097};
    JgsObj *objects=calloc(4097,sizeof *objects);JgsBatch *batches=calloc(4097,sizeof *batches);
    StageBatchBound *bounds=calloc(4097,sizeof *bounds);assert(objects && batches && bounds);
    JgsVert vertices[6]={0};unsigned short idx[3]={0,1,2};
    for(unsigned i=0;i<6;i++){vertices[i].x=i%3==0?-1:i%3==1?1:0;vertices[i].y=i%3==2?1:-1;vertices[i].z=i<3?500:2000;vertices[i].color=0xffffffff;}
    objects[0]=(JgsObj){.cz=1200,.r=1000,.first_batch=4095,.n_batch=2};
    batches[4095]=(JgsBatch){.n_vert=3,.n_idx=3,.flags=JGS_B_NOTEX};
    batches[4096]=(JgsBatch){.vert_off=3,.n_vert=3,.n_idx=3,.flags=JGS_B_NOTEX|JGS_B_ALPHA};
    bounds[4095]=(StageBatchBound){.cz=500,.r=2};bounds[4096]=(StageBatchBound){.cz=2000,.r=2};
    Stage s={.base=&pixel,.h=&h,.obj=objects,.batch=batches,.batch_bounds=bounds,.vert=vertices,.idx=idx,.sky_explicit=1};
    float clip[16],planes[6][4],f[3];camera((float[3]){0},0,clip,planes,f);
    render(&s,planes,clip,1);assert(draw_triangles==2);
    stage_draw_distance(&s,1200);uint64_t hash=render(&s,planes,clip,1);assert(draw_triangles==1 && stage_prepared.draw_valid);
    assert(hash==render(&s,planes,clip,0) && draw_triangles==1);
    /* Mask-array overflow still rejects a whole distant object. */
    h.n_obj=4097;objects[0].n_batch=1;objects[4096]=(JgsObj){.cz=2000,.r=2,.first_batch=4096,.n_batch=1};
    hash=render(&s,planes,clip,1);assert(draw_triangles==1 && !stage_prepared.visible_valid);
    assert(hash==render(&s,planes,clip,0));
    /* Shared local geometry is never tested as though it were world space. */
    objects[4096].flags=JGS_O_INSTANCE;assert(!stage_distance_batch(&s,4096,4096));
    assert(stage_distance_object(&s,4096));
    /* Disabling the gameplay gate restores both draws. */
    h.n_obj=1;objects[0].n_batch=2;stage_draw_distance(&s,0);render(&s,planes,clip,1);assert(draw_triangles==2);
    stage_prepared_forget();free(objects);free(batches);free(bounds);distance_cases+=6;
}
static void prove_batch(const Stage *s,unsigned o,unsigned b,const float clip[16])
{
    double length=sqrt((double)clip[12]*clip[12]+(double)clip[13]*clip[13]+(double)clip[14]*clip[14]);
    const StageInstance *instance=stage_object_instance(s,o);const JgsBatch *batch=s->batch+b;
    const JgsVert *v=stage_batch_vertices(s,batch);
    for(unsigned j=0;j<batch->n_vert;j++) {
        float p[3];stage_instance_point(instance,v+j,p);
        double depth=((double)clip[12]*p[0]+(double)clip[13]*p[1]+(double)clip[14]*p[2]+clip[15])/length;
        assert(depth>1200);proved_vertices++;
    }
    removed_batches++;
}
static void prove_inside_batch(const Stage *s,unsigned o,unsigned b,const float clip[16])
{
    /* Independent double-precision check of the actual world vertices,
       not a second use of the parent/child bounding equations. */
    double length=sqrt((double)clip[12]*clip[12]+(double)clip[13]*clip[13]+(double)clip[14]*clip[14]);
    const StageInstance *instance=stage_object_instance(s,o);const JgsBatch *batch=s->batch+b;
    const JgsVert *v=stage_batch_vertices(s,batch);
    assert(!stage_distance_batch(s,o,b));
    for(unsigned j=0;j<batch->n_vert;j++) {
        float p[3];stage_instance_point(instance,v+j,p);
        double depth=((double)clip[12]*p[0]+(double)clip[13]*p[1]+(double)clip[14]*p[2]+clip[15])/length;
        assert(depth<1200);inside_vertices++;
    }
    inside_batches++;
}
static void check_view(Stage *s,const float eye[3],const float forward[3],const float clip[16],int sector,const char *label)
{
    float planes[6][4],guard[6][4];clip_planes(clip,planes,guard);
    float tangent=sqrtf((clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14])/(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]));
    stage_render_sector(s,sector);stage_render_view(s,eye,forward,tangent,NULL);
    stage_draw_distance(s,0);visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
    render(s,planes,clip,1);unsigned old_draws=draw_calls,old_triangles=draw_triangles;
    stage_draw_distance(s,1200);visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
#ifdef JGR_TEST_PARENT_PROOFS
    test_parent_proofs=0;stage_prepared_forget();
#endif
    uint64_t hash=render(s,planes,clip,1);unsigned new_draws=draw_calls,new_triangles=draw_triangles;
#ifdef JGR_TEST_PARENT_PROOFS
    StagePreparedDraw reference=stage_prepared;
    test_parent_proofs=1;stage_prepared_forget();
    visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
    assert(hash==render(s,planes,clip,1) && new_draws==draw_calls && new_triangles==draw_triangles);
    assert(!memcmp(reference.masks,stage_prepared.masks,sizeof reference.masks));
    assert(reference.batch_capacity==stage_prepared.batch_capacity);
    assert(!memcmp(reference.draw_count,stage_prepared.draw_count,sizeof reference.draw_count));
    parent_views++;
#endif
    /* Compact-list and overflow/scan paths agree on geometry and state. */
    visibility_selection.valid=0;occlusion_backoff=occlusion_idle_searches=0;
    assert(hash==render(s,planes,clip,0) && new_draws==draw_calls && new_triangles==draw_triangles);
    for(unsigned o=0;o<s->h->n_obj;o++) {
        int all=stage_distance_object(s,o),inside=stage_distance_object_result(s,o,1)<0;
        const JgsObj *object=s->obj+o;
        for(unsigned b=object->first_batch;b<object->first_batch+object->n_batch;b++) {
            if(all || stage_distance_batch(s,o,b))prove_batch(s,o,b,clip);
            if(inside)prove_inside_batch(s,o,b,clip);
        }
    }
    if(label)printf("saved_view=%s draws=%u->%u triangles=%u->%u forward_limit=1200\n",label,old_draws,new_draws,old_triangles,new_triangles);
    distance_cases++;
}
static void load_numbers(const char *directory,const char *name,void *out,unsigned bytes)
{
    char path[1024];snprintf(path,sizeof path,"%s/%s",directory,name);FILE *f=fopen(path,"rb");assert(f);
    assert(!fseek(f,48,SEEK_SET) && fread(out,1,bytes,f)==bytes);fclose(f);
}
static void check_shibuya_task_views(Stage *s)
{
    const float forward[3]={0,0,1};
    ObjectView small={0},medium={0};
    for(unsigned i=0;i<source_render.h->records;i++) {
        const StageRenderRecord *r=source_render.record+i;
        const ObjectView *expected=NULL;
        if(i>=695 && i<714)expected=&small;
        if((i>=688 && i<694) || (i>=715 && i<723))expected=&medium;
        assert((r->kind==0 ? shibuya_static_task_view(r,&small,&medium):NULL)==expected);
        if(!expected)continue;
        stage_render_sector(s,r->sector);
        float eye[3]={r->position[0],r->position[1],r->position[2]-110};
        stage_render_view(s,eye,forward,.8f,NULL);stage_render_prepare(s);
        assert(source_render.choice[i]==1);
        eye[2]=r->position[2]-(expected==&small ? 231.f:2001.f);
        stage_render_view(s,eye,forward,.8f,NULL);stage_render_prepare(s);
        assert(!source_render.choice[i]);
        /* Within either circle but beyond the side of the pickup wedge. */
        eye[0]-=40;eye[2]=r->position[2];
        stage_render_view(s,eye,forward,.8f,NULL);stage_render_prepare(s);
        assert(!source_render.choice[i]);
    }
}
static void grind_building_depth(Stage *s)
{
    const StageBuildingDepth *d=source_render.building_depth;
    if(!d)return; /* Legacy JRS1 banks have no original node centers. */
    assert(d->near_count==452 && d->far_count==344);
    const float forward[3]={0,1,0};
    for(unsigned far=0;far<=1;far++){
        const JgsObj *mesh=s->obj+(far?source_render.h->near_objects:0);
        const float *center=d->center[far?d->near_count:0];
        /* The first skyline mesh has a very different JGS vertex mean.
           Camera-forward Y also proves this is not radial or horizontal. */
        assert(fabsf(center[1]-mesh->cy)>100.f);
        float eye[3]={center[0]+10000.f,center[1]-3000.f,center[2]};
        stage_set_source_rendering(0,far,1);
        stage_render_view(s,eye,forward,1.f,NULL);stage_render_prepare(s);
        assert(stage_building_z(center,eye,forward)==3000.f && stage_render_object(s,mesh));
        eye[1]-=.5f;
        stage_render_view(s,eye,forward,1.f,NULL);stage_render_prepare(s);
        assert(source_render.check_building_depth && !stage_render_object(s,mesh));
        stage_set_source_rendering(0,far,0);stage_render_prepare(s);
        assert(stage_render_object(s,mesh));
        stage_set_source_rendering(0,far,1);eye[1]+=1.f;
        stage_render_view(s,eye,forward,1.f,NULL);stage_render_prepare(s);
        assert(stage_render_object(s,mesh));
        eye[1]+=7000.f;
        stage_render_view(s,eye,forward,1.f,NULL);stage_render_prepare(s);
        assert(!source_render.check_building_depth && stage_render_object(s,mesh));
        stage_render_view(s,eye,(float[3]){0},1.f,NULL);
        assert(!source_render.check_building_depth);
    }
    /* A distant camera must leave ordinary street fixtures alone. */
    stage_set_source_rendering(0,0,1);
    stage_render_view(s,(float[3]){0,-9000,0},forward,1.f,NULL);stage_render_prepare(s);
    assert(source_render.check_building_depth && stage_render_object(s,s->obj+d->near_count));
    stage_set_source_rendering(1,1,1);
    /* Move beyond the normal playable cameras. Render the sector-zero
       skyline through both the compact list and full traversal paths. */
    float eye[3]={d->center[0][0],d->center[0][1],d->center[0][2]-3200.f};
    float clip[16],planes[6][4],look[3];camera(eye,0,clip,planes,look);
    stage_render_sector(s,0);stage_render_view(s,eye,look,1.f/1.3f,NULL);
    assert(source_render.check_building_depth);stage_draw_distance(s,0);
    for(int list=0;list<=1;list++){
        source_render.check_building_depth=0;stage_prepared_forget();render(s,planes,clip,list);
        unsigned before=draw_triangles;
        source_render.check_building_depth=1;stage_prepared_forget();render(s,planes,clip,list);
        assert(draw_triangles<before);
        printf("Grind skyline depth check: visible_list=%d triangles=%u->%u\n",list,before,draw_triangles);
    }
}
static void real_stage(const char *path)
{
    Stage s={0};load(&s,path);s.sky_explicit=1;
    char side[1024];strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
    strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));visibility_early_boxes=1;
    if(source_render.h->stage==1) {
        assert(source_render.h->key==saved_stage_key);
        check_shibuya_task_views(&s);
        for(unsigned i=0;i<sizeof saved_views/sizeof *saved_views;i++) {
            const SavedView *v=saved_views+i;check_view(&s,v->eye,v->forward,v->clip,v->sector,v->name);
        }
    }
    if(source_render.h->stage==6){
        grind_building_depth(&s);
        /* Looking north from the recorded rooftop eye sees the always-
           admitted sector-zero skyline beyond the generic city limit. */
        const float eye[3]={7.86035f,283.f,-53.82643f};
        float clip[16],planes[6][4],forward[3];camera(eye,0.f,clip,planes,forward);
        stage_render_sector(&s,58);stage_render_view(&s,eye,forward,1.f/1.3f,NULL);
        assert(!source_render.check_building_depth);
        stage_draw_distance(&s,1500.f);render(&s,planes,clip,1);
        unsigned chopped=draw_triangles;
        stage_draw_distance(&s,stage_gameplay_forward_limit(6));render(&s,planes,clip,1);
        assert(draw_triangles>chopped);
    }
    for(unsigned sector=0;sector<source_render.h->sectors;sector+=3) {
        const StageRenderRecord *r=source_render.record+(sector*7)%source_render.h->records;
        float eye[3]={r->position[0]+30,r->position[1]+18,r->position[2]+40},clip[16],planes[6][4],f[3];
        for(unsigned frame=0;frame<2;frame++){camera(eye,sector*.41f+frame*.06f,clip,planes,f);check_view(&s,eye,f,clip,sector,NULL);eye[0]+=30;}
    }
    forget_textures(&s);free(s.object_passes);free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
}
#ifndef STAGE_DISTANCE_NO_MAIN
int main(int argc,char **argv)
{
    boundaries();synthetic();
    if(argc>1) {
        char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
        load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
        load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
        load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
        for(int i=1;i<argc;i++)real_stage(argv[i]);assert(proved_vertices && removed_batches && inside_vertices && inside_batches);
#ifdef JGR_TEST_PARENT_PROOFS
        assert(parent_views>100);
#endif
    }
    printf("city distance checks passed: cases=%u rejected_vertex_proofs=%u rejected_batches=%u\n",distance_cases,proved_vertices,removed_batches);
    printf("parent containment checks passed: views=%u inside_vertex_proofs=%u inside_batches=%u\n",parent_views,inside_vertices,inside_batches);
}
#endif
