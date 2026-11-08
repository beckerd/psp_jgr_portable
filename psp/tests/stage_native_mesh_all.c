/* Real banks: atomic restoration, alias safety, materials/LOD identity,
   native endpoint attributes, and moving-camera guard clipping. */
#define JGR_CITY_MESH_REDUCE 1
static void observe_native(int,int,int,const void *,const void *);
#define JGR_TEST_DRAW_OBSERVER observe_native
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"
#include "citysky.h"
static unsigned native_target_count(void){return sizeof native_mesh_targets/sizeof *native_mesh_targets+sizeof native_mesh_more_targets/sizeof *native_mesh_more_targets;}
static const struct NativeMeshTarget *native_target(unsigned i){unsigned n=sizeof native_mesh_targets/sizeof *native_mesh_targets;return i<n ? native_mesh_targets+i:native_mesh_more_targets+(i-n);}
static int observing;
static float native_guard[6][4];
static unsigned native_views,native_vertices;
typedef struct {unsigned object;JgsVert before[3],after[3];} NativeSignReference;
static NativeSignReference *native_sign_reference;
static unsigned native_sign_count;
static void capture_signs(Stage *s,int after)
{
    const StageSignSet *set=stage_sign_set(((const StageVisibilityHeader *)visibility_arena)->key);
    if(!set)return;
    if(!after){native_sign_count=set->count*2;native_sign_reference=calloc(native_sign_count,sizeof *native_sign_reference);assert(native_sign_reference);}
    for(unsigned i=0;i<set->count;i++) {
        const StageSignOffset *r=set->records+i;const JgsBatch *b=s->batch+r->batch;
        const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b)+r->index;
        for(unsigned k=0;k<6;k++) {
            NativeSignReference *q=native_sign_reference+i*2+k/3;q->object=r->object;
            (after ? q->after:q->before)[k%3]=v[ix[k]];
        }
    }
}
static void reference_signs(unsigned object,float (*reference)[3][5],unsigned count)
{
    for(unsigned s=0;s<native_sign_count;s++)if(native_sign_reference[s].object==object) {
        const NativeSignReference *sign=native_sign_reference+s;int matched=0;
        for(unsigned r=0;r<count && !matched;r++)for(unsigned turn=0;turn<3 && !matched;turn++) {
            int equal=1;
            for(unsigned k=0;k<3;k++) {
                const JgsVert *p=sign->before+k;float value[5]={p->x,p->y,p->z,p->u,p->v};
                for(unsigned d=0;d<5;d++)if(fabsf(value[d]-reference[r][(k+turn)%3][d])>.002f)equal=0;
            }
            if(equal) {
                for(unsigned k=0;k<3;k++) {
                    const JgsVert *p=sign->after+k;float value[5]={p->x,p->y,p->z,p->u,p->v};
                    memcpy(reference[r][(k+turn)%3],value,sizeof value);
                }
                matched=1;
            }
        }
        assert(matched);
    }
}
static void observe_native(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(!observing)return;
    assert(primitive==GU_TRIANGLES && count%3==0);
    const unsigned short *ix=indices;const JgsVert *v=vertices;
    for(unsigned i=0;i<(unsigned)count;i++) {
        const JgsVert *p=v+(ix ? ix[i]:i);
        assert(isfinite(p->x) && isfinite(p->y) && isfinite(p->z) && isfinite(p->u) && isfinite(p->v));
        for(unsigned k=0;k<6;k++) {
            const float *q=native_guard[k];
            double distance=(double)q[0]*p->x+(double)q[1]*p->y+(double)q[2]*p->z+q[3];
            assert(distance>-.25);
        }
        native_vertices++;
    }
}
static uint64_t native_hash(Stage *s,const unsigned char *selected,int which)
{
    draw_hash=UINT64_C(1469598103934665603);
    for(unsigned i=0;i<s->h->n_batch;i++)if(native_mesh_selected(selected,i)==which) {
        const JgsBatch *b=s->batch+i;record_bytes(b,sizeof *b);
        record_bytes(stage_batch_vertices(s,b),b->n_vert*sizeof(JgsVert));
        record_bytes(stage_batch_indices(s,b),b->n_idx*sizeof(unsigned short));
    }
    return draw_hash;
}
static void verify_source(const struct NativeMeshTarget *target,Stage *s)
{
    const char *directory=getenv("JGR_NATIVE_REFERENCE");if(!directory)return;
    char path[1024];snprintf(path,sizeof path,"%s/reference-%u-%u.bin",directory,target->stage,target->object);
    FILE *f=fopen(path,"rb");assert(f);
    float (*reference)[3][5]=malloc(target->triangles*sizeof *reference);assert(reference);
    assert(fread(reference,sizeof *reference,target->triangles,f)==target->triangles && fgetc(f)==EOF);fclose(f);
    reference_signs(target->object,reference,target->triangles);
    unsigned char *used=calloc(target->triangles,1);assert(used);
    const JgsObj *o=s->obj+target->object;
    for(unsigned bi=o->first_batch;bi<o->first_batch+o->n_batch;bi++) {
        const JgsBatch *b=s->batch+bi;const JgsVert *v=stage_batch_vertices(s,b);
        const unsigned short *ix=stage_batch_indices(s,b);
        for(unsigned i=0;i<b->n_idx;i+=3) {
            int matched=0;
            for(unsigned r=0;r<target->triangles && !matched;r++)if(!used[r])
                for(unsigned turn=0;turn<3 && !matched;turn++) {
                    int equal=1;
                    for(unsigned k=0;k<3;k++) {
                        const JgsVert *p=v+ix[i+k];const float actual[5]={p->x,p->y,p->z,p->u,p->v};
                        for(unsigned d=0;d<5;d++)if(fabsf(actual[d]-reference[r][(k+turn)%3][d])>.002f)equal=0;
                    }
                    if(equal){used[r]=1;matched=1;}
                }
            assert(matched);
        }
    }
    for(unsigned i=0;i<target->triangles;i++)assert(used[i]);free(used);free(reference);
}
static void moving_views(Stage *s,unsigned stage)
{
    for(unsigned t=0;t<native_target_count();t++) {
        const struct NativeMeshTarget *target=native_target(t);if(target->stage!=stage)continue;
        const JgsObj *o=s->obj+target->object;
        for(unsigned frame=0;frame<8;frame++) {
            float yaw=frame*.78539816f,r=frame%3 ? o->r*.7f:12.f;
            float eye[3]={o->cx+r*sinf(yaw),o->cy+(frame%5-2.f)*25.f,o->cz+r*cosf(yaw)};
            float clip[16],planes[6][4],forward[3];camera(eye,yaw+3.14159265f,clip,planes,forward);
            clip_planes(clip,planes,native_guard);stage_frame_begin();record_reset();observing=1;
            for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)
                draw_batch_geometry(s,s->batch+b,planes,native_guard,63,1);
            observing=0;native_views++;
        }
    }
}
static void reservation_boundaries(void)
{
    JgsVert vertices[24]={0};unsigned short indices[36]={0};
    JgsHeader h={.n_batch=3};JgsBatch batch[3]={
        {.n_vert=24,.n_idx=36}, {.n_vert=6,.n_idx=12},
        {.vert_off=18,.idx_off=30,.n_vert=6,.n_idx=6}};
    Stage s={.h=&h,.batch=batch,.vert=vertices,.idx=indices};unsigned char selected=1;
    NativeMeshPlan plans[2]={{.batch=0,.nvert=6,.nidx=9},{.batch=0,.nvert=6,.nidx=9}};
    assert(native_mesh_reserve(&s,&selected,plans,2,0,0) && plans[0].vert_off==6);
    assert(native_mesh_reserve(&s,&selected,plans,2,0,1) && plans[0].idx_off==12);
    assert(native_mesh_reserve(&s,&selected,plans,2,1,0) && plans[1].vert_off==12);
    assert(native_mesh_reserve(&s,&selected,plans,2,1,1) && plans[1].idx_off==21);
    plans[1].nvert=7;plans[1].nidx=10;
    assert(!native_mesh_reserve(&s,&selected,plans,2,1,0));
    assert(!native_mesh_reserve(&s,&selected,plans,2,1,1));
}
static void native_test_pages(Stage *s)
{
    s->geometry=calloc(s->h->n_batch,sizeof *s->geometry);unsigned *order=malloc(s->h->n_batch*sizeof *order);
    assert(s->geometry && order);
    for(unsigned kind=0;kind<2;kind++) {
        unsigned stride=kind ? 2:sizeof(JgsVert);
        for(unsigned i=0;i<s->h->n_batch;i++) {
            unsigned position=kind ? s->batch[i].idx_off:s->batch[i].vert_off,j=i;
            while(j && (kind ? s->batch[order[j-1]].idx_off:s->batch[order[j-1]].vert_off)>position){order[j]=order[j-1];j--;}
            order[j]=i;
        }
        for(unsigned first=0;first<s->h->n_batch;) {
            const JgsBatch *b=s->batch+order[first];unsigned start=kind ? b->idx_off:b->vert_off;
            unsigned end=start+(kind ? b->n_idx:b->n_vert),last=first+1;
            while(last<s->h->n_batch) {
                b=s->batch+order[last];unsigned stop=kind ? b->idx_off+b->n_idx:b->vert_off+b->n_vert;
                if(stop>end && (stop-start)*stride>128u*1024u)break;
                if(stop>end)end=stop;last++;
            }
            StageGeometryPage *p=malloc(64+(end-start)*stride);assert(p);
            p->next=s->geometry_pages;s->geometry_pages=p;p->kind=kind;p->offset=start;p->count=end-start;
            unsigned char *data=(unsigned char *)p+64;
            memcpy(data,kind ? (void *)(s->idx+start):(void *)(s->vert+start),(end-start)*stride);
            for(unsigned i=first;i<last;i++) {
                unsigned bi=order[i];b=s->batch+bi;
                if(kind)s->geometry[bi].indices=(unsigned short *)data+b->idx_off-start;
                else s->geometry[bi].vertices=(JgsVert *)data+b->vert_off-start;
            }
            first=last;
        }
    }
    free(order);s->vert=NULL;s->idx=NULL;
}
static void check_native(const char *name,int split)
{
    Stage s={0};char path[1024],directory[1024];strcpy(path,name);strcpy(directory,name);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    load(&s,name);strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
    strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));
    unsigned stage=source_render.h->stage;capture_signs(&s,0);stage_apply_sign_offsets(&s);capture_signs(&s,1);assert(!citysky_bind_stage(&s,stage));
    if(split)native_test_pages(&s);
    unsigned char *selected=calloc((s.h->n_batch+7)/8,1);assert(selected);unsigned first=~0u,expected=0,objects=0;
    for(unsigned t=0;t<native_target_count();t++) {
        const struct NativeMeshTarget *target=native_target(t);if(target->stage!=stage)continue;
        const JgsObj *o=s.obj+target->object;expected+=target->triangles;objects++;
        if(first==~0u)first=o->first_batch;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)selected[b>>3]|=1u<<(b&7);
    }
    assert(first!=~0u);unsigned out[6];JgsBatch *b=s.batch+first;
    uint64_t before=native_hash(&s,selected,1),others=native_hash(&s,selected,0);
#ifdef JGR_TEST_NATIVE_ALLOCATION
    const unsigned failures[]={0,2,5};
    for(unsigned i=0;i<3;i++) {
        native_fail_allocation=failures[i];native_allocation_count=0;
        assert(!stage_restore_native_mesh(&s,out) && !s.native_mesh_batches);
        assert(native_hash(&s,selected,1)==before && native_hash(&s,selected,0)==others);
    }
    native_fail_allocation=-1;
#endif
    JgsVert *v=(JgsVert *)stage_batch_vertices(&s,b);unsigned short *ix=(unsigned short *)stage_batch_indices(&s,b);
    float saved=v[ix[0]].x;v[ix[0]].x=NAN;assert(!stage_restore_native_mesh(&s,out));v[ix[0]].x=saved;
    unsigned short index=ix[0];ix[0]=65535;assert(!stage_restore_native_mesh(&s,out));ix[0]=index;
    assert(native_hash(&s,selected,1)==before && native_hash(&s,selected,0)==others && !s.native_mesh_batches);
    JgsObj *old_objects=malloc(s.h->n_obj*sizeof *old_objects);assert(old_objects);
    memcpy(old_objects,s.obj,s.h->n_obj*sizeof *old_objects);
    JgsBatch *old_batches=malloc(s.h->n_batch*sizeof *old_batches);assert(old_batches);
    memcpy(old_batches,s.batch,s.h->n_batch*sizeof *old_batches);
    assert(stage_restore_native_mesh(&s,out));assert(out[1]==expected && out[4]==objects);
    assert(native_hash(&s,selected,0)==others);
    assert(!memcmp(old_objects,s.obj,s.h->n_obj*sizeof *old_objects));
    for(unsigned i=0;i<s.h->n_batch;i++) {
        assert(old_batches[i].tex==s.batch[i].tex && old_batches[i].flags==s.batch[i].flags);
        if(!native_mesh_selected(selected,i))continue;
        const JgsBatch *b=s.batch+i;const JgsVert *v=stage_batch_vertices(&s,b);const unsigned short *ix=stage_batch_indices(&s,b);
        for(unsigned k=0;k<b->n_idx;k++)assert(ix[k]<b->n_vert);
        const StageBatchBound *bound=s.batch_bounds+i;
        for(unsigned k=0;k<b->n_vert;k++) {
            double x=(double)v[k].x-bound->cx,y=(double)v[k].y-bound->cy,z=(double)v[k].z-bound->cz;
            assert(sqrt(x*x+y*y+z*z)<=bound->r+.002);
        }
    }
    for(unsigned t=0;t<native_target_count();t++) {
        const struct NativeMeshTarget *target=native_target(t);if(target->stage!=stage)continue;
        const JgsObj *o=s.obj+target->object;unsigned triangles=0;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)triangles+=s.batch[b].n_idx/3;
        assert(triangles==target->triangles);verify_source(target,&s);
    }
    uint64_t restored=native_hash(&s,selected,1);unsigned reduced[6];
    assert(!stage_restore_native_mesh(&s,reduced));assert(native_hash(&s,selected,1)==restored);
    stage_reduce_city_mesh(&s,reduced);assert(native_hash(&s,selected,1)==restored);
    if(stage==2){unsigned water[4];assert(stage_reduce_water_mesh(&s,water));assert(water[1]==8);}
    moving_views(&s,stage);
    printf("native stage=%u split=%d objects=%u triangles=%u->%u vertices=%u->%u batches=%u other_geometry_unchanged=1\n",
        stage,split,out[4],out[0],out[1],out[2],out[3],out[5]);
    free(old_batches);free(old_objects);free(selected);stage_free(&s);
    free(native_sign_reference);native_sign_reference=NULL;native_sign_count=0;
}
static void native_lights(const char *name,int paged)
{
    Stage s={0};load(&s,name);if(paged)native_test_pages(&s);
    unsigned char selected[6]={0};unsigned out[6];
    for(unsigned i=0;i<sizeof native_light_targets/sizeof *native_light_targets;i++) {
        const JgsObj *o=s.obj+native_light_targets[i].object;selected[o->first_batch>>3]|=1u<<(o->first_batch&7);
    }
    uint64_t before=native_hash(&s,selected,0);assert(stage_restore_light_mesh(&s,out));
    assert(out[0]==337 && out[1]==85 && out[4]==9);assert(native_hash(&s,selected,0)==before);
    assert(!stage_restore_light_mesh(&s,out));
    for(unsigned i=0;i<sizeof native_light_targets/sizeof *native_light_targets;i++) {
        const struct NativeMeshTarget *t=native_light_targets+i;const JgsObj *o=s.obj+t->object;
        assert(s.batch[o->first_batch].n_idx==t->triangles*3);verify_source(t,&s);
        for(unsigned frame=0;frame<8;frame++) {
            float eye[3]={o->cx+10*sinf(frame),o->cy+3,o->cz+10*cosf(frame)},clip[16],planes[6][4],forward[3];
            camera(eye,frame*.78539816f,clip,planes,forward);clip_planes(clip,planes,native_guard);
            stage_frame_begin();record_reset();observing=1;draw_batch_geometry(&s,s.batch+o->first_batch,planes,native_guard,63,1);observing=0;native_views++;
        }
    }
    stage_free(&s);
}
int main(int argc,char **argv)
{
    assert(argc==7);reservation_boundaries();
    for(unsigned i=1;i<6;i++){check_native(argv[i],0);check_native(argv[i],1);}
    native_lights(argv[6],0);native_lights(argv[6],1);
    printf("native moving_views=%u guard_safe_vertices=%u checks passed\n",native_views,native_vertices);
    return 0;
}
