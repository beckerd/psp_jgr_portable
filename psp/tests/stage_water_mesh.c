/* Real prepared banks, independent coverage/attribute checks, and moving
   cameras through the production renderer under ASan/UBSan. */
#define JGR_CITY_MESH_REDUCE 1
static void observe_water(int,int,int,const void *,const void *);
#define JGR_TEST_DRAW_OBSERVER observe_water
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"
static int observe;
static float water_guard[6][4];
static unsigned water_drawn,water_views,water_vertices,max_water_drawn;
static double maximum_uv_error;
static void observe_water(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(!observe)return;
    const unsigned short *ix=indices;const JgsVert *v=vertices;
    if(gu.texture!=water_surface.data+1088+water_surface.frame*4096)return;
    for(int i=0;i<count;i+=3) {
        const JgsVert *a=v+(ix ? ix[i]:i);if(a->y!=-10.f)continue;
        water_drawn++;
        for(unsigned k=0;k<3;k++) {
            const JgsVert *p=v+(ix ? ix[i+k]:(unsigned)i+k);
            assert(p->y==-10.f && isfinite(p->u) && isfinite(p->v));
            for(unsigned j=0;j<6;j++) {
                const float *q=water_guard[j];
                double d=(double)q[0]*p->x+(double)q[1]*p->y+(double)q[2]*p->z+q[3];
                assert(d>-.1); /* world-space allowance for clipped float intersections */
            }
            water_vertices++;
        }
    }
}
static double cross(const JgsVert *a,const JgsVert *b,const JgsVert *c)
{return ((double)b->x-a->x)*((double)c->z-a->z)-((double)b->z-a->z)*((double)c->x-a->x);}
static int contains(const WaterTriangle *t,const JgsVert *p,double tolerance,int attributes)
{
    double area=cross(t->v,t->v+1,t->v+2),w[3];assert(area<0);
    w[0]=cross(p,t->v+1,t->v+2)/area;w[1]=cross(t->v,p,t->v+2)/area;w[2]=1-w[0]-w[1];
    if(w[0]<-tolerance || w[1]<-tolerance || w[2]<-tolerance)return 0;
    if(attributes) {
        double u=0,v=0;for(unsigned k=0;k<3;k++){u+=w[k]*t->v[k].u;v+=w[k]*t->v[k].v;assert(p->color==t->v[k].color && p->y==t->v[k].y);}
        double error=fmax(fabs(p->u-u),fabs(p->v-v));if(error>maximum_uv_error)maximum_uv_error=error;
        assert(error<2e-5);
    }
    return 1;
}
static uint64_t other_geometry(Stage *s)
{
    draw_hash=UINT64_C(1469598103934665603);
    for(unsigned i=0;i<s->h->n_batch;i++)if(i!=1277 && i!=1278) {
        const JgsBatch *b=s->batch+i;record_bytes(b,sizeof *b);
        record_bytes(stage_batch_vertices(s,b),b->n_vert*sizeof(JgsVert));
        record_bytes(stage_batch_indices(s,b),b->n_idx*sizeof(unsigned short));
    }
    return draw_hash;
}
static void failed_attempts(Stage *s)
{
    JgsBatch *b=s->batch+1277;unsigned out[4];
    JgsVert *v=(JgsVert *)stage_batch_vertices(s,b);
    unsigned short *ix=(unsigned short *)stage_batch_indices(s,b);
    float old=v[0].u;v[0].u=NAN;assert(!stage_reduce_water_mesh(s,out));v[0].u=old;
    unsigned short index=ix[0];ix[0]=65535;assert(!stage_reduce_water_mesh(s,out));ix[0]=index;
    unsigned color=v[0].color;v[0].color^=1;assert(!stage_reduce_water_mesh(s,out));v[0].color=color;
    JgsBatch saved=s->batch[0];StageBatchGeometry geometry={0};
    if(s->geometry)geometry=s->geometry[0];
    s->batch[0].idx_off=b->idx_off+b->n_idx-24;s->batch[0].n_idx=3;
    if(s->geometry)s->geometry[0].indices=ix+b->n_idx-24;
    assert(!stage_reduce_water_mesh(s,out));s->batch[0]=saved;
    if(s->geometry)s->geometry[0]=geometry;
    assert(b->n_idx==60000 && s->obj[261].n_batch==2);
}
static const struct {int sector;float eye[3],clip[16];} water_saved_views[]={
    {36,{-27.4438267f,18.0000019f,-96.3791733f},{-.94696784f,0,-.270299822f,-52.0396957f,-.044181332f,1.73039305f,.154784784f,-17.4415531f,-.273367733f,-.0926480889f,.957715988f,70.4671478f,-.273294866f,-.0926233903f,.957460642f,86.446228f}},
    {3,{226.738113f,77.9999924f,-119.62326f},{.968378663f,0,-.179033235f,-240.984879f,-.0292635169f,1.73039305f,-.158284381f,-147.269989f,-.181065261f,-.0926480517f,-.979369819f,-84.8766022f,-.181016997f,-.092623353f,-.979108691f,-68.856102f}}
};
static void draw_view(Stage *s,const float eye[3],const float clip[16],int sector)
{
    float planes[6][4],forward[3]={clip[12],clip[13],clip[14]};clip_planes(clip,planes,water_guard);
    stage_render_sector(s,sector);stage_render_view(s,eye,forward,1.f,NULL);stage_draw_distance(s,1200);
    stage_frame_begin();record_reset();water_drawn=0;observe=1;
    stage_prepare_draw(s,planes,clip,0);stage_draw(s,planes,clip,0);observe=0;
    assert(water_drawn<=8*9);if(water_drawn>max_water_drawn)max_water_drawn=water_drawn;water_views++;
}
static void check_bank(const char *name,int split)
{
    char path[1024],directory[1024];strcpy(path,name);strcpy(directory,name);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    Stage s={0};load(&s,name);strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
    strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));assert(water_surface.owner==&s);
    s.obj[1049].flags|=JGS_O_SKY;s.obj[1050].flags|=JGS_O_SKY;s.sky_explicit=1;
    if(split) {
        s.geometry=malloc(s.h->n_batch*sizeof *s.geometry);assert(s.geometry);
        for(unsigned b=0;b<s.h->n_batch;b++)s.geometry[b]=(StageBatchGeometry){s.vert+s.batch[b].vert_off,s.idx+s.batch[b].idx_off};
    }
    unsigned reduced[6];stage_reduce_city_mesh(&s,reduced);uint64_t unchanged=other_geometry(&s);
    WaterTriangle *original=malloc(33676*sizeof *original);assert(original);unsigned n=0;
    for(unsigned b=1277;b<=1278;b++) {
        const JgsBatch *batch=s.batch+b;const JgsVert *v=stage_batch_vertices(&s,batch);const unsigned short *ix=stage_batch_indices(&s,batch);
        for(unsigned i=0;i<batch->n_idx;i+=3){for(unsigned k=0;k<3;k++)original[n].v[k]=v[ix[i+k]];n++;}
    }
    assert(n==33676);failed_attempts(&s);
    unsigned out[4];assert(stage_reduce_water_mesh(&s,out));assert(out[0]==33676 && out[1]==8 && out[2]==17230 && out[3]==8);
    assert(other_geometry(&s)==unchanged);assert(s.obj[261].n_batch==1);
    const JgsBatch *b=s.batch+1277;const JgsVert *v=stage_batch_vertices(&s,b);const unsigned short *ix=stage_batch_indices(&s,b);
    WaterTriangle restored[8];for(unsigned i=0;i<24;i++)restored[i/3].v[i%3]=v[ix[i]];
    const char *dump=getenv("JGR_WATER_DUMP");
    if(dump && !split){FILE *f=fopen(dump,"wb");assert(f && fwrite(restored,1,sizeof restored,f)==sizeof restored);fclose(f);}
    double before=0,after=0;
    for(unsigned i=0;i<n;i++) {
        const WaterTriangle *t=original+i;JgsVert center=t->v[0];
        center.x=(float)(((double)t->v[0].x+t->v[1].x+t->v[2].x)/3);center.z=(float)(((double)t->v[0].z+t->v[1].z+t->v[2].z)/3);
        unsigned j;for(j=0;j<8;j++)if(contains(restored+j,&center,1e-7,0))break;assert(j<8);
        for(unsigned k=0;k<3;k++)assert(contains(restored+j,t->v+k,1e-7,1));
        double area=cross(t->v,t->v+1,t->v+2);assert(area<0);before+=area;
    }
    for(unsigned i=0;i<8;i++)after+=cross(restored[i].v,restored[i].v+1,restored[i].v+2);
    assert(fabs(before-after)<.01);
    for(unsigned i=0;i<8;i++)assert(!contains(restored+i,&(JgsVert){.x=159.5f,.z=245},0,0)); /* original opening */
    assert(!stage_reduce_water_mesh(&s,out)); /* repeat does not reinterpret compacted storage */
    stage_render_mission(&s,36,0);
    for(unsigned i=0;i<2;i++){draw_view(&s,water_saved_views[i].eye,water_saved_views[i].clip,water_saved_views[i].sector);printf("water saved_view=%u submitted=%u\n",i+1,water_drawn);assert(water_drawn);}
    for(unsigned frame=0;frame<160;frame++) {
        float eye[3]={159.f+550.f*sinf(frame*.13f),frame%5==0 ? -10.01f:frame%5==1 ? -9.99f:18.f+frame,245.f+600.f*cosf(frame*.17f)};
        float clip[16],planes[6][4],forward[3];camera(eye,frame*.21f,clip,planes,forward);
        stage_water_step(&s,1.f/30.f);unsigned animation=water_surface.frame;draw_view(&s,eye,clip,36);
        assert(animation==(frame+1)%16 && water_surface.frame==animation);
    }
    for(unsigned frame=0;frame<32;frame++){stage_water_step(&s,1.f/30.f);assert(water_surface.frame==(frame+1)%16);}
    stage_render_mission(&s,36,0);assert(stage_render_object(&s,s.obj+261));
    stage_render_mission(&s,50,1);assert(!stage_render_object(&s,s.obj+261) && stage_render_object(&s,s.obj+262));
    stage_render_sector(&s,98);assert(!stage_render_object(&s,s.obj+261) && !stage_render_object(&s,s.obj+262));
    free(original);stage_free(&s);assert(!water_surface.owner);
}
int main(int argc,char **argv)
{
    assert(argc==2);check_bank(argv[1],0);check_bank(argv[1],1);
    printf("water triangles=33676->8 vertices=17230->8 coverage_winding_hole_preserved=1 max_uv_error=%g camera_views=%u guard_safe_vertices=%u max_submitted=%u other_batches_unchanged=1\n",
        maximum_uv_error,water_views,water_vertices,max_water_drawn);
    puts("water mesh checks passed");return 0;
}
