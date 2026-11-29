#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stage.h"
typedef struct {float center[3],extent[3];} StageBox;
typedef struct {float point[4][3],area[3],center[3],radius;unsigned short owner,count;} StageOccluder;
typedef struct {char magic[4];unsigned objects,occluders,key;int x,z;unsigned w,h,groups;} StageVisibilityHeader;
static unsigned char *visibility_arena;
static const unsigned char *visibility_owner;
static float (*visibility_batch_extents)[3];
static unsigned visibility_batch_count;
static struct {unsigned valid;} visibility_selection;
static unsigned fences,writebacks,invalidations;
static unsigned point_invalidations;
static void point_cache_clear(const Stage *s){assert(s);point_invalidations++;}
static void gfx_wait_idle(void){fences++;}
static void sceKernelDcacheWritebackAll(void){writebacks++;}
static void stage_prepared_forget(void){invalidations++;}
static void stage_frustum_forget(void){}
#include "stage_clip_groups.inc"
#include "stage_sign_offsets.inc"
#ifdef JGR_TEST_SHADOW_OFFSETS
static const StageSignSet *test_shadow_set(unsigned key)
{
    for(unsigned i=0;i<sizeof stage_shadow_sets/sizeof *stage_shadow_sets;i++)
        if(stage_shadow_sets[i].key==key)return stage_shadow_sets+i;
    return NULL;
}
#define stage_sign_set test_shadow_set
#define stage_apply_sign_offsets stage_apply_shadow_offsets
#endif
#ifdef JGR_TEST_DETACHED_OFFSETS
static const StageSignSet *test_detached_set(unsigned key)
{
    for(unsigned i=0;i<sizeof stage_detached_sets/sizeof *stage_detached_sets;i++)
        if(stage_detached_sets[i].key==key)return stage_detached_sets+i;
    return NULL;
}
#define stage_sign_set test_detached_set
#define stage_apply_sign_offsets stage_apply_detached_offsets
#endif
static const StageSignSet *selection;

static unsigned char *read_file(const char *path,size_t *size)
{
    FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);*size=ftell(f);rewind(f);
    unsigned char *p=malloc(*size);assert(p && fread(p,1,*size,f)==*size);fclose(f);return p;
}
static void bounds(Stage *s)
{
    s->batch_bounds=calloc(s->h->n_batch,sizeof *s->batch_bounds);assert(s->batch_bounds);
    visibility_batch_count=s->h->n_batch;
    visibility_batch_extents=calloc(visibility_batch_count,sizeof *visibility_batch_extents);
    assert(visibility_batch_extents);
    for(unsigned b=0;b<s->h->n_batch;b++) {
        const JgsBatch *batch=s->batch+b;const JgsVert *v=stage_batch_vertices(s,batch);
        if(!batch->n_vert) {
            s->batch_bounds[b]=(StageBatchBound){0,0,0,INFINITY};
            for(unsigned k=0;k<3;k++)visibility_batch_extents[b][k]=INFINITY;
            continue;
        }
        float lo[3]={INFINITY,INFINITY,INFINITY},hi[3]={-INFINITY,-INFINITY,-INFINITY};
        for(unsigned j=0;j<batch->n_vert;j++)for(unsigned k=0;k<3;k++) {
            float p=(&v[j].x)[k];if(p<lo[k])lo[k]=p;if(p>hi[k])hi[k]=p;
        }
        for(unsigned k=0;k<3;k++) {
            (&s->batch_bounds[b].cx)[k]=(lo[k]+hi[k])*.5f;
            visibility_batch_extents[b][k]=(hi[k]-lo[k])*.5f+.05f;
        }
        float dx=hi[0]-lo[0],dy=hi[1]-lo[1],dz=hi[2]-lo[2];
        StageBatchBound *bound=s->batch_bounds+b;
        bound->r=sqrtf(dx*dx+dy*dy+dz*dz)*.5f;
        bound->r+=.05f+(fabsf(bound->cx)+fabsf(bound->cy)+fabsf(bound->cz)+bound->r)*1e-5f;
    }
    prepare_clip_groups(s);
}
static void verify(Stage *s,const unsigned char *original,int paged)
{
    const JgsHeader *h=(const void *)original;
    const JgsVert *ov=(const void *)(original+h->off_vert);
    unsigned panels=selection->count;
    const StageSignOffset *records=selection->records;
    StageBox *box=(void *)(visibility_arena+sizeof(StageVisibilityHeader));
    for(unsigned b=0;b<h->n_batch;b++) {
        const JgsBatch *batch=s->batch+b;const JgsVert *v=stage_batch_vertices(s,batch);
        for(unsigned j=0;j<batch->n_vert;j++) {
            const JgsVert *old=ov+batch->vert_off+j;
            int chosen=0;float distance=.25f;
            for(unsigned r=0;r<panels;r++) {
                const StageSignOffset *p=records+r;
                if((paged ? p->batch==b:s->batch[p->batch].vert_off+p->vertex<=batch->vert_off+j &&
                     batch->vert_off+j<s->batch[p->batch].vert_off+p->vertex+4u) &&
                   (!paged || (j>=p->vertex && j<p->vertex+4u))) {
                    chosen=1;distance=p->distance>0.f ? p->distance:.25f;
                }
            }
            assert(!memcmp(v+j,old,12)); /* exact UV/color preservation */
            if(!chosen){assert(!memcmp(v+j,old,sizeof *v));continue;}
            float dx=v[j].x-old->x,dy=v[j].y-old->y,dz=v[j].z-old->z;
            assert(fabsf(sqrtf(dx*dx+dy*dy+dz*dz)-distance)<.0005f);
            for(unsigned k=0;k<3;k++)
                assert(fabsf((&v[j].x)[k]-(&s->batch_bounds[b].cx)[k])<=visibility_batch_extents[b][k]);
        }
    }
    unsigned traffic=0;
    for(unsigned r=0;r<panels;r++) {
        const StageSignOffset *p=records+r;
        const JgsBatch *b=s->batch+p->batch;
        const JgsVert *v=stage_batch_vertices(s,b)+p->vertex;
        const unsigned short *ix=stage_batch_indices(s,b)+p->index;
        const JgsVert *old=ov+b->vert_off;
        float a[3]={old[ix[1]].x-old[ix[0]].x,old[ix[1]].y-old[ix[0]].y,old[ix[1]].z-old[ix[0]].z};
        float c[3]={old[ix[2]].x-old[ix[0]].x,old[ix[2]].y-old[ix[0]].y,old[ix[2]].z-old[ix[0]].z};
        float n[3]={a[1]*c[2]-a[2]*c[1],a[2]*c[0]-a[0]*c[2],a[0]*c[1]-a[1]*c[0]};
        float len=sqrtf(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        if(selection->key==0x9a04d69cu && b->tex==179) {
            traffic++;
            assert(b->flags==JGS_B_ALPHA);
            assert((p->batch==1662 || p->batch==1663 || p->batch==4191 || p->batch==4192) ?
                (p->index==48 || p->index==60 || p->index==72 || p->index==84 ||
                 p->index==204 || p->index==216 || p->index==228 || p->index==240 ||
                 p->index==252 || p->index==264 || p->index==276):
                ((p->batch==1664 || p->batch==4193) &&
                 (p->index==18 || p->index==30 || p->index==168 || p->index==180 ||
                  p->index==192 || p->index==204 || p->index==216 || p->index==228 || p->index==240)));
            /* Grey rears follow their fronts except the final no-U-turn
               sign, whose rear is stored at triangle 4 in the source bank.
               Shared and paged LOD storage must both end at ~0.267 gap,
               never at a doubled 0.517 offset from aliasing. */
            const JgsVert *all=stage_batch_vertices(s,b);
            unsigned rear_index=((p->batch==1664 || p->batch==4193) && p->index==240) ?
                stage_batch_indices(s,b)[12]:ix[6];
            const JgsVert *rear=all+rear_index;
            float gap=0,oldgap=0;
            for(unsigned k=0;k<3;k++) {
                gap+=((&v[0].x)[k]-(&rear->x)[k])*n[k]/len;
                oldgap+=((&old[p->vertex].x)[k]-(&old[rear_index].x)[k])*n[k]/len;
            }
            assert(oldgap>.016f && oldgap<.018f);
            assert(gap>.266f && gap<.268f);
        }
        for(unsigned j=0;j<4u;j++)for(unsigned k=0;k<3;k++) {
            float distance=p->distance>0.f ? p->distance:.25f;
            float expected=(&old[p->vertex+j].x)[k]+distance*n[k]/len;
            assert(fabsf((&v[j].x)[k]-expected)<.0003f);
            assert(fabsf((&v[j].x)[k]-box[p->object].center[k])<=box[p->object].extent[k]);
        }
    }
    assert(traffic==(selection->key==0x9a04d69cu ? 62u:0u));
    /* Every drawn point remains within its actual object/batch/clip bounds. */
    for(unsigned r=0;r<panels;r++) {
        const StageSignOffset *p=records+r;const JgsObj *o=s->obj+p->object;
        const JgsBatch *b=s->batch+p->batch;const JgsVert *v=stage_batch_vertices(s,b)+p->vertex;
        const StageBatchBound *bound=s->batch_bounds+p->batch;
        for(unsigned j=0;j<4;j++) {
            float x=v[j].x-o->cx,y=v[j].y-o->cy,z=v[j].z-o->cz;
            assert(x*x+y*y+z*z<=o->r*o->r+.001f);
            x=v[j].x-bound->cx;y=v[j].y-bound->cy;z=v[j].z-bound->cz;
            assert(x*x+y*y+z*z<=bound->r*bound->r+.001f);
        }
    }
    if(s->clip_groups)for(unsigned bi=0;bi<h->n_batch;bi++) {
        unsigned directory=s->clip_groups[bi];if(directory==~0u)continue;
        const JgsBatch *b=s->batch+bi;const JgsVert *v=stage_batch_vertices(s,b);
        const unsigned short *ix=stage_batch_indices(s,b);unsigned first=directory&~STAGE_CLIP_REFINED;
        unsigned ref=reference_group_count(s,b);
        for(unsigned level=0;level<2;level++) {
            if(level ? !(directory&STAGE_CLIP_REFINED):!ref)continue;
            unsigned step=level ? 96:STAGE_CLIP_GROUP_INDICES;
            for(unsigned start=0;start<b->n_idx;start+=step) {
                const StageBatchBound *bound=s->group_bounds+first+(level ? ref:0)+start/step;
                unsigned end=start+step;if(end>b->n_idx)end=b->n_idx;
                for(unsigned j=start;j<end;j++) {
                    float x=v[ix[j]].x-bound->cx,y=v[ix[j]].y-bound->cy,z=v[ix[j]].z-bound->cz;
                    assert(x*x+y*y+z*z<=bound->r*bound->r+.01f);
                }
            }
        }
    }
}

int main(int argc,char **argv)
{
    assert(argc==3);size_t bytes,vbytes;
    unsigned char *data=read_file(argv[1],&bytes),*original=malloc(bytes);
    visibility_arena=read_file(argv[2],&vbytes);
    unsigned char *vbackup=malloc(vbytes);assert(original && vbackup);
    memcpy(original,data,bytes);memcpy(vbackup,visibility_arena,vbytes);
    JgsHeader *h=(void *)data;
    Stage s={.base=data,.h=h,.obj=(void *)(data+h->off_obj),.batch=(void *)(data+h->off_batch),
             .vert=(void *)(data+h->off_vert),.idx=(void *)(data+h->off_idx)};
    selection=stage_sign_set(((StageVisibilityHeader *)visibility_arena)->key);assert(selection);
    unsigned count=selection->count;const StageSignOffset *records=selection->records;
    assert(count>30);assert(!stage_apply_sign_offsets(NULL));assert(!stage_apply_sign_offsets(&s));
    visibility_owner=data;StageVisibilityHeader *vh=(void *)visibility_arena;
    unsigned key=vh->key;vh->key^=1;assert(!stage_apply_sign_offsets(&s));vh->key=key;
    StageSignOffset invalid=*records;invalid.distance=NAN;
    StageSignSet bad_distance={key,1,&invalid};
    assert(stage_apply_surface_offsets(&s,&bad_distance,.25f)==-1 && !fences);
    invalid.distance=4.25f;
    assert(stage_apply_surface_offsets(&s,&bad_distance,.25f)==-1 && !fences);
    const StageSignOffset *last=records+count-1;
    unsigned short saved=s.batch[last->batch].n_idx;s.batch[last->batch].n_idx=1;
    assert(stage_apply_sign_offsets(&s)==-1 && !fences);
    s.batch[last->batch].n_idx=saved;assert(!memcmp(data,original,bytes));
    /* Exact original material flags are required; validation stays atomic. */
    unsigned first_batch=records[0].batch;
    unsigned short saved_flags=s.batch[first_batch].flags;
    s.batch[first_batch].flags^=JGS_B_ALPHA;
    assert(stage_apply_sign_offsets(&s)==-1 && !fences);
    s.batch[first_batch].flags=saved_flags;assert(!memcmp(data,original,bytes));
    size_t occ_start=sizeof *vh+h->n_obj*sizeof(StageBox);
    if(selection->track_strips) {
        StageOccluder *occ=(void *)(visibility_arena+occ_start);
        occ[551].point[0][1]+=1.f;
        int stationary_tracks=(int)(count-selection->track_strips);
        assert(stage_apply_sign_offsets(&s)==stationary_tracks && stage_apply_sign_offsets(&s)==stationary_tracks);
        const JgsVert *authored=(const void *)(original+h->off_vert);
        for(unsigned b=1771;b<=1773;b++)
            assert(!memcmp(stage_batch_vertices(&s,s.batch+b),authored+s.batch[b].vert_off,4*sizeof *authored));
        stage_sign_offsets_forget(&s);
    }
    for(unsigned paged=0;paged<2;paged++) {
        memcpy(data,original,bytes);memcpy(visibility_arena,vbackup,vbytes);
        if(paged) {
            s.geometry=calloc(h->n_batch,sizeof *s.geometry);assert(s.geometry);
            for(unsigned b=0;b<h->n_batch;b++) {
                const JgsBatch *p=s.batch+b;unsigned n=p->n_vert*sizeof(JgsVert);
                s.geometry[b].vertices=malloc(n?n:1);assert(s.geometry[b].vertices);
                memcpy(s.geometry[b].vertices,s.vert+p->vert_off,n);
                s.geometry[b].indices=s.idx+p->idx_off;
            }
        }
        bounds(&s);unsigned oldf=fences,oldw=writebacks,oldi=invalidations,oldp=point_invalidations;
        unsigned char *clip_before=NULL;
        if(s.clip_groups){clip_before=malloc(s.clip_group_bytes);assert(clip_before);memcpy(clip_before,s.clip_groups,s.clip_group_bytes);}
        StageBatchBound *batch_before=malloc(h->n_batch*sizeof *batch_before);assert(batch_before);
        memcpy(batch_before,s.batch_bounds,h->n_batch*sizeof *batch_before);
        assert(stage_apply_sign_offsets(&s)==(int)count);
        assert(fences==oldf+1 && writebacks==oldw+1 && invalidations==oldi+1 && point_invalidations==oldp+1);
        verify(&s,original,paged);
        for(unsigned repeat=0;repeat<100;repeat++)assert(stage_apply_sign_offsets(&s)==(int)count);
        assert(fences==oldf+1 && writebacks==oldw+1 && point_invalidations==oldp+1);verify(&s,original,paged);
        /* In bank metadata, only selected object radii may grow. */
        unsigned char *header=malloc(h->off_vert);assert(header);memcpy(header,original,h->off_vert);
        JgsObj *expected=(void *)(header+h->off_obj);
        for(unsigned oi=0;oi<h->n_obj;oi++) {
            int chosen=0;float distance=.25f;
            for(unsigned r=0;r<count;r++)if(records[r].object==oi) {
                chosen=1;if(records[r].distance>distance)distance=records[r].distance;
            }
            if(chosen){assert(s.obj[oi].r>=expected[oi].r && s.obj[oi].r<=expected[oi].r+distance+.003f);expected[oi].r=s.obj[oi].r;}
        }
        assert(!memcmp(data,header,h->off_vert));free(header);
        for(unsigned bi=0;bi<h->n_batch;bi++) {
            assert(!memcmp(s.batch_bounds+bi,batch_before+bi,12));
            assert(s.batch_bounds[bi].r>=batch_before[bi].r);
        }
        free(batch_before);
        if(clip_before) {
            unsigned table=h->n_batch*sizeof(unsigned);
            assert(!memcmp(clip_before,s.clip_groups,table));
            StageBatchBound *old=(void *)(clip_before+table);
            unsigned groups=s.group_boxes ? (StageBatchBound *)s.group_boxes-s.group_bounds:(s.clip_group_bytes-table)/sizeof *old;
            for(unsigned i=0;i<groups;i++){assert(!memcmp(old+i,s.group_bounds+i,12));assert(s.group_bounds[i].r>=old[i].r);}
            free(clip_before);
        }
        assert(!memcmp(data+h->off_idx,original+h->off_idx,bytes-h->off_idx));
        /* Exactly three inset rectangles follow their supporting quads. */
        const StageOccluder *actual=(const void *)(visibility_arena+occ_start);
        const StageOccluder *authored=(const void *)(vbackup+occ_start);
        for(unsigned j=0;j<vh->occluders;j++) {
            StageOccluder expected=authored[j];
            if(selection->track_strips && j>=551 && j<=553) {
                assert(expected.owner==876-(j-551) && expected.count==4);
                expected.center[1]+=.125f;
                for(unsigned i=0;i<4;i++)expected.point[i][1]+=.125f;
            }
            assert(!memcmp(actual+j,&expected,sizeof expected));
        }
        size_t rest=occ_start+vh->occluders*sizeof *actual;
        assert(!memcmp(visibility_arena+rest,vbackup+rest,vbytes-rest));
        stage_sign_offsets_forget(&s);assert(!sign_offset_owner && !shadow_offset_owner && !detached_offset_owner);
        free(s.batch_bounds);s.batch_bounds=NULL;free(visibility_batch_extents);visibility_batch_extents=NULL;
        free(s.clip_groups);s.clip_groups=NULL;s.group_bounds=NULL;
        if(paged) {
            assert(!memcmp(data+h->off_vert,original+h->off_vert,bytes-h->off_vert));
            for(unsigned b=0;b<h->n_batch;b++)free(s.geometry[b].vertices);
            free(s.geometry);s.geometry=NULL;
        }
    }
    free(data);free(original);free(vbackup);free(visibility_arena);
    printf("Stage key %08x, %u records: ",selection->key,count);
    puts("Sign offsets: bank binding, atomic rejection, aliases, paged storage, reload, exact untouched data, bounds and idempotence passed.");
    return 0;
}
