/* Compare the ordered triangles (including material, animated UV and depth
   offset) handed to GU by the CPU and by the ME light-packet consumer. */
#define JGR_TEST_TRIANGLE_STREAM 1
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"

static unsigned checked_views,triangles,clipped,biased,chunks;

static void finish_job(GrindLightJob *job)
{
    unsigned steps=0;
    do{assert(++steps<5000);}while(!grind_light_step(job));
    chunks+=steps;
    for(unsigned i=0;i<job->run_count;i++){
        if(job->runs[i].expanded)clipped+=job->runs[i].count/3;
        if(job->runs[i].bias)biased+=job->runs[i].count/3;
    }
}

static void draw_case(Stage *s,const GrindLightJob *job,const GrindLight *sources,unsigned count,int worker)
{
    record_reset();stage_grind_lights_scope(worker ? job:NULL);
    StageObjectBatch batch;stage_object_batch_begin(&batch,s);
    for(unsigned i=0;i<count;i++){
        const GrindLight *l=sources+i;
        unsigned clock=job->clocks[i],offset=0;
        int admit=!!(l->source_flags&8) || object_circle_visible(&job->medium,l->position[0],l->position[1],l->position[2]);
        for(unsigned k=0;k<7;k++)if(clock>=l->times[k])offset+=30;
        if(clock>=l->times[7])offset=0;
        if(worker && job->count){
            assert(admit==job->admit[i] && (!admit || offset==job->offset[i]));
            offset=job->offset[i];
        }
        if(!admit)continue;
        for(unsigned k=0;k<l->count;k++){
            assert(job->ready[l->first+k]);
            stage_draw_placed_object(s,&batch,l->first+k,job->has_clip ? job->clip:NULL,l->texture,offset/256.f);
        }
    }
    stage_object_batch_end(&batch);stage_grind_lights_scope(NULL);
    assert(!gu_depthoffset);
}

static void compare(Stage *s,GrindLightJob *job,const GrindLight *sources,unsigned count)
{
    finish_job(job);
    draw_case(s,job,sources,count,0);
    uint64_t original=draw_hash;unsigned n=draw_triangles;
    draw_case(s,job,sources,count,1);
    if(draw_hash!=original || draw_triangles!=n){
        fprintf(stderr,"view %u object %u clipped %u depth %u, triangles %u/%u\n",
                checked_views,sources[0].first,job->has_clip,job->depth_bias,n,draw_triangles);abort();
    }
    checked_views++;triangles+=n;
}

int main(int argc,char **argv)
{
    assert(argc==3);Stage s={0};load(&s,argv[1]);assert(s.h->n_obj==47);
    GrindLight sources[GRIND_LIGHT_GROUPS];
    FILE *f=fopen(argv[2],"rb");assert(f && !fseek(f,4864,SEEK_SET));
    assert(fread(sources,sizeof sources,1,f)==1);fclose(f);
    for(unsigned i=0;i<GRIND_LIGHT_GROUPS;i++)
        assert(sources[i].period && sources[i].first+sources[i].count<=GRIND_LIGHT_OBJECTS);
    for(unsigned depth=0;depth<2;depth++){
        grind_light_owner=depth ? &s:NULL;assert(stage_grind_lights_depth(&s)==(int)depth);
        for(unsigned object=0;object<47;object++)for(unsigned frame=0;frame<12;frame++){
            GrindLightJob job={.stage=&s,.has_clip=!!frame,.depth_bias=depth,.objects=UINT64_C(1)<<object};
            GrindLight one={.first=object,.count=1,.texture=1,.source_flags=8,.times={1,2,3,4,5,6,7,8}};
            const JgsObj *o=s.obj+object;float yaw=.537f*frame,r=frame%3 ? 12.f:o->r+10.f;
            float eye[3]={o->cx+r*sinf(yaw),o->cy+(frame%5-2.f)*3,o->cz+r*cosf(yaw)},p[6][4],forward[3];
            camera(eye,yaw+3.14159265f,job.clip,p,forward);job.clocks[0]=frame;
            compare(&s,&job,&one,1);
        }
        for(unsigned frame=0;frame<96;frame++){
            GrindLightJob job={.stage=&s,.has_clip=1,.depth_bias=depth,.count=GRIND_LIGHT_GROUPS};
            memcpy(job.sources,sources,sizeof sources);
            const JgsObj *o=s.obj+frame%47;float yaw=frame*.163f;
            float eye[3]={o->cx+50*sinf(yaw),o->cy+5,o->cz+50*cosf(yaw)},p[6][4],forward[3];
            camera(eye,yaw+3.14159265f,job.clip,p,forward);
            job.medium=(ObjectView){.valid=1,.cx=eye[0],.cz=eye[2],.radius2=62500.f};
            for(unsigned i=0;i<GRIND_LIGHT_GROUPS;i++)job.clocks[i]=(frame*7+i)%sources[i].period;
            compare(&s,&job,sources,GRIND_LIGHT_GROUPS);
        }
    }
    assert(triangles && clipped && biased);
    /* A packet may have no completed geometry for a placement. This draw
       must stay empty even though the ordinary unclipped object is visible. */
    GrindLightJob cold={.stage=&s};
    record_reset();stage_grind_lights_scope(&cold);
    stage_draw_placed_object(&s,NULL,1,NULL,1,0.f);
    assert(!draw_triangles && !test_gu_calls);
    stage_grind_lights_scope(NULL);
    stage_draw_placed_object(&s,NULL,1,NULL,1,0.f);
    assert(draw_triangles);
    /* Keep the packet from the preceding view. Only its geometry is
       retained: the retail 500 comparison always uses the current view. */
    GrindLightJob retained={.stage=&s,.depth_bias=1,.objects=UINT64_C(1)<<1};
    finish_job(&retained);stage_grind_lights_scope(&retained);grind_light_owner=&s;
    grind_light_centers.count=GRIND_LIGHT_CENTER_COUNT;
    float *center=grind_light_centers.centers[1];
    center[0]=s.obj[1].cx;center[1]=s.obj[1].cy;center[2]=s.obj[1].cz+5.f;
    float live[16]={0};live[14]=1.f;
    for(unsigned i=0;i<3;i++){
        live[15]=500.f-center[2]+(i==1 ? .25f:0.f);
        record_reset();stage_draw_placed_object(&s,NULL,1,live,1,0.f);
        assert((draw_triangles!=0)==(i!=1));
    }
    grind_light_centers.count=0;
    live[15]=501.f-s.obj[1].cz;
    assert(!stage_light_beyond_draw_depth(s.obj+1,1,live));
    live[15]+=s.obj[1].r;
    assert(stage_light_beyond_draw_depth(s.obj+1,1,live));
    stage_grind_lights_scope(NULL);
    grind_light_owner=NULL;stage_free(&s);
    printf("Grind light checks passed: %u moving views, %u triangles, %u clipped, %u depth-biased, %u chunks\n",
           checked_views,triangles,clipped,biased,chunks);
    return 0;
}
