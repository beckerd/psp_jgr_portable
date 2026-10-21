#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stage.h"
typedef struct {float center[3],extent[3];} StageBox;
typedef struct {char magic[4];unsigned objects,occluders,key;int x,z;unsigned w,h,groups;} StageVisibilityHeader;
static unsigned char *visibility_arena;
static const unsigned char *visibility_owner;
static float (*visibility_batch_extents)[3];
static unsigned visibility_batch_count;
static struct {unsigned valid;} visibility_selection;
static unsigned fences,writebacks,invalidations;
static void gfx_wait_idle(void){fences++;}
static void sceKernelDcacheWritebackAll(void){writebacks++;}
static void stage_prepared_forget(void){invalidations++;}
#include "stage_sign_offsets.inc"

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
        float lo[3]={INFINITY,INFINITY,INFINITY},hi[3]={-INFINITY,-INFINITY,-INFINITY};
        for(unsigned j=0;j<batch->n_vert;j++)for(unsigned k=0;k<3;k++) {
            float p=(&v[j].x)[k];if(p<lo[k])lo[k]=p;if(p>hi[k])hi[k]=p;
        }
        for(unsigned k=0;k<3;k++) {
            (&s->batch_bounds[b].cx)[k]=(lo[k]+hi[k])*.5f;
            visibility_batch_extents[b][k]=(hi[k]-lo[k])*.5f+.05f;
        }
    }
}
static void verify(Stage *s,const unsigned char *original,int paged)
{
    const JgsHeader *h=(const void *)original;
    const JgsVert *ov=(const void *)(original+h->off_vert);
    unsigned panels=sizeof stage_sign_offsets/sizeof *stage_sign_offsets;
    StageBox *box=(void *)(visibility_arena+sizeof(StageVisibilityHeader));
    for(unsigned b=0;b<h->n_batch;b++) {
        const JgsBatch *batch=s->batch+b;const JgsVert *v=stage_batch_vertices(s,batch);
        for(unsigned j=0;j<batch->n_vert;j++) {
            const JgsVert *old=ov+batch->vert_off+j;
            int chosen=0;
            for(unsigned r=0;r<panels;r++) {
                const StageSignOffset *p=stage_sign_offsets+r;
                if((paged ? p->batch==b:s->batch[p->batch].vert_off+p->vertex<=batch->vert_off+j &&
                     batch->vert_off+j<s->batch[p->batch].vert_off+p->vertex+p->count) &&
                   (!paged || (j>=p->vertex && j<p->vertex+p->count)))chosen=1;
            }
            assert(!memcmp(v+j,old,12)); /* exact UV/color preservation */
            if(!chosen){assert(!memcmp(v+j,old,sizeof *v));continue;}
            float dx=v[j].x-old->x,dy=v[j].y-old->y,dz=v[j].z-old->z;
            assert(fabsf(sqrtf(dx*dx+dy*dy+dz*dz)-.25f)<.0005f);
            for(unsigned k=0;k<3;k++)
                assert(fabsf((&v[j].x)[k]-(&s->batch_bounds[b].cx)[k])<=visibility_batch_extents[b][k]);
        }
    }
    unsigned traffic=0;
    for(unsigned r=0;r<panels;r++) {
        const StageSignOffset *p=stage_sign_offsets+r;
        const JgsBatch *b=s->batch+p->batch;
        const JgsVert *v=stage_batch_vertices(s,b)+p->vertex;
        const unsigned short *ix=stage_batch_indices(s,b)+p->index;
        const JgsVert *old=ov+b->vert_off;
        float a[3]={old[ix[1]].x-old[ix[0]].x,old[ix[1]].y-old[ix[0]].y,old[ix[1]].z-old[ix[0]].z};
        float c[3]={old[ix[2]].x-old[ix[0]].x,old[ix[2]].y-old[ix[0]].y,old[ix[2]].z-old[ix[0]].z};
        float n[3]={a[1]*c[2]-a[2]*c[1],a[2]*c[0]-a[0]*c[2],a[0]*c[1]-a[1]*c[0]};
        float len=sqrtf(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        if(b->tex==179) {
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
        for(unsigned j=0;j<p->count;j++)for(unsigned k=0;k<3;k++) {
            float expected=(&old[p->vertex+j].x)[k]+.25f*n[k]/len;
            assert(fabsf((&v[j].x)[k]-expected)<.0003f);
            assert(fabsf((&v[j].x)[k]-box[p->object].center[k])<=box[p->object].extent[k]);
        }
    }
    assert(traffic==62);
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
    unsigned count=sizeof stage_sign_offsets/sizeof *stage_sign_offsets;
    assert(count>30);assert(!stage_apply_sign_offsets(NULL));assert(!stage_apply_sign_offsets(&s));
    visibility_owner=data;StageVisibilityHeader *vh=(void *)visibility_arena;
    unsigned key=vh->key;vh->key^=1;assert(!stage_apply_sign_offsets(&s));vh->key=key;
    const StageSignOffset *last=stage_sign_offsets+count-1;
    unsigned short saved=s.batch[last->batch].n_idx;s.batch[last->batch].n_idx=1;
    assert(stage_apply_sign_offsets(&s)==-1 && !fences);
    s.batch[last->batch].n_idx=saved;assert(!memcmp(data,original,bytes));
    /* Only certified alpha-atlas front faces are admitted. Validation is
       atomic even when the invalid descriptor comes after other panels. */
    s.batch[1662].flags=0;
    assert(stage_apply_sign_offsets(&s)==-1 && !fences);
    s.batch[1662].flags=JGS_B_ALPHA;
    unsigned first_batch=stage_sign_offsets[0].batch;s.batch[first_batch].flags=JGS_B_ALPHA;
    assert(stage_apply_sign_offsets(&s)==-1 && !fences);
    s.batch[first_batch].flags=0;assert(!memcmp(data,original,bytes));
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
        bounds(&s);unsigned oldf=fences,oldw=writebacks,oldi=invalidations;
        assert(stage_apply_sign_offsets(&s)==(int)count);
        assert(fences==oldf+1 && writebacks==oldw+1 && invalidations==oldi+1);
        verify(&s,original,paged);
        for(unsigned repeat=0;repeat<100;repeat++)assert(stage_apply_sign_offsets(&s)==(int)count);
        assert(fences==oldf+1 && writebacks==oldw+1);verify(&s,original,paged);
        assert(!memcmp(data,original,h->off_vert));
        assert(!memcmp(data+h->off_idx,original+h->off_idx,bytes-h->off_idx));
        /* Boxes may grow; all occluders/grid/group data remains byte exact. */
        size_t rest=sizeof(StageVisibilityHeader)+h->n_obj*sizeof(StageBox);
        assert(!memcmp(visibility_arena+rest,vbackup+rest,vbytes-rest));
        stage_sign_offsets_forget(&s);assert(!sign_offset_owner);
        free(s.batch_bounds);s.batch_bounds=NULL;free(visibility_batch_extents);visibility_batch_extents=NULL;
        if(paged) {
            assert(!memcmp(data,original,bytes));
            for(unsigned b=0;b<h->n_batch;b++)free(s.geometry[b].vertices);
            free(s.geometry);s.geometry=NULL;
        }
    }
    free(data);free(original);free(vbackup);free(visibility_arena);
    puts("Sign offsets: bank binding, atomic rejection, aliases, paged storage, reload, exact untouched data, bounds and idempotence passed.");
    return 0;
}
