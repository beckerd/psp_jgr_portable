/* Reverse the converter's 120-unit edge subdivisions for source-verified
   city meshes. This is an atomic load-time operation, before the ordinary
   bounded city reducer. Never decimate an authored face or change an LOD.
   All output uses existing geometry storage; only batch bookkeeping survives
   loading. The PSP guard clipper still handles every moving camera. */
#include "native_mesh_merge.h"
#include "stage_native_mesh_targets.inc"
typedef struct {
    unsigned batch,vert_off,idx_off,nvert,nidx;
    JgsVert *vertices,*dest_vertices;
    unsigned short *indices,*dest_indices;
} NativeMeshPlan;
static int native_mesh_selected(const unsigned char *bits,unsigned i)
{return (bits[i>>3]>>(i&7))&1;}

/* Packed banks can alias both complete streams and short prefixes. Search
   retired selected spans, excluding EVERY immutable owner and previously
   reserved output. Keep each allocation inside one original batch span,
   so this also works with fragmented geometry pages. */
static int native_mesh_reserve(Stage *s,const unsigned char *selected,
    NativeMeshPlan *plans,unsigned count,unsigned at,int indices)
{
    unsigned unit=indices ? sizeof(unsigned short):sizeof(JgsVert);
    unsigned need=(indices ? plans[at].nidx:plans[at].nvert)*unit;
    for(unsigned arena=0;arena<count;arena++) {
        const JgsBatch *b=s->batch+plans[arena].batch;
        uintptr_t start=(uintptr_t)(indices ? (const void *)stage_batch_indices(s,b):
            (const void *)stage_batch_vertices(s,b));
        unsigned size=(indices ? b->n_idx:b->n_vert)*unit;
        for(unsigned offset=0;offset<=size && need<=size-offset;) {
            uintptr_t low=start+offset,high=low+need,next=low;
            for(unsigned i=0;i<s->h->n_batch;i++)if(!native_mesh_selected(selected,i)) {
                const JgsBatch *other=s->batch+i;
                uintptr_t p=(uintptr_t)(indices ? (const void *)stage_batch_indices(s,other):
                    (const void *)stage_batch_vertices(s,other));
                unsigned bytes=(indices ? other->n_idx:other->n_vert)*unit;
                if(bytes && low<p+bytes && p<high && p+bytes>next)next=p+bytes;
            }
            for(unsigned i=0;i<at;i++) {
                uintptr_t p=(uintptr_t)(indices ? (void *)plans[i].dest_indices:(void *)plans[i].dest_vertices);
                unsigned bytes=(indices ? plans[i].nidx:plans[i].nvert)*unit;
                if(bytes && low<p+bytes && p<high && p+bytes>next)next=p+bytes;
            }
            if(next==low) {
                if(indices){plans[at].dest_indices=(unsigned short *)low;plans[at].idx_off=b->idx_off+offset/unit;}
                else {plans[at].dest_vertices=(JgsVert *)low;plans[at].vert_off=b->vert_off+offset/unit;}
                return 1;
            }
            if(next-start>size)break;
            offset=((unsigned)(next-start)+unit-1)/unit*unit;
        }
    }
    return 0;
}
static int native_mesh_reconstruct(Stage *s,NativeMeshPlan *p,
    NativeTriangle *stack,unsigned capacity)
{
    const JgsBatch *b=s->batch+p->batch;
    if(!b->n_idx || b->n_idx%3 || !group_batch_indices_valid(s,b))return 0;
    const JgsVert *v=stage_batch_vertices(s,b);
    const unsigned short *ix=stage_batch_indices(s,b);unsigned count=0;
    for(unsigned i=0;i<b->n_idx;i+=3) {
        if(count==capacity)return 0;
        for(unsigned k=0;k<3;k++) {
            if(ix[i+k]>=b->n_vert)return 0;
            const JgsVert *p=v+ix[i+k];
            if(!isfinite(p->x) || !isfinite(p->y) || !isfinite(p->z) ||
               !isfinite(p->u) || !isfinite(p->v))return 0;
            stack[count].v[k]=*p;
        }
        count++;
        while(count>1) {
            NativeTriangle parent;
            if(!native_mesh_merge(stack+count-2,stack+count-1,&parent))break;
            stack[count-2]=parent;count--;
        }
    }
    if(count>capacity-64)return 0;
    p->vertices=malloc(count*3*sizeof *p->vertices);
    p->indices=malloc(count*3*sizeof *p->indices);
    if(!p->vertices || !p->indices)return 0;
    p->nidx=count*3;
    for(unsigned i=0;i<p->nidx;i++) {
        const JgsVert *v=&stack[i/3].v[i%3];unsigned j;
        for(j=0;j<p->nvert;j++)if(!memcmp(v,p->vertices+j,sizeof *v))break;
        if(j==p->nvert)p->vertices[p->nvert++]=*v;
        p->indices[i]=(unsigned short)j;
    }
    return 1;
}
static int stage_restore_primary_mesh(Stage *s,unsigned out[6])
{
    memset(out,0,6*sizeof *out);
    if(!s || !s->h || source_render.owner!=s || !source_render.h ||
       s->native_mesh_batches || s->mesh_reduced)return 0;
    unsigned stage=source_render.h->stage,count=0,objects=0,capacity=0;
    unsigned char *selected=calloc((s->h->n_batch+7)/8,1);
    NativeMeshPlan *plans=NULL;NativeTriangle *stack=NULL;int result=0;
    if(!selected)return 0;
    for(unsigned t=0;t<sizeof native_mesh_targets/sizeof *native_mesh_targets;t++) {
        const struct NativeMeshTarget *target=native_mesh_targets+t;
        if(target->stage!=stage)continue;
        if(target->object>=s->h->n_obj)goto done;
        const JgsObj *o=s->obj+target->object;
        if(o->flags!=target->flags || o->pad!=target->record || o->n_batch!=target->batches ||
           o->first_batch>s->h->n_batch || o->n_batch>s->h->n_batch-o->first_batch ||
           stage_object_instance(s,target->object))goto done;
        if(o->pad && (o->pad>source_render.h->records ||
           source_render.record[o->pad-1].source!=target->source))goto done;
        if(!o->pad && (water_surface.owner!=s || source_render.h->near_objects!=1051))goto done;
        unsigned triangles=0;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {
            if(native_mesh_selected(selected,b))goto done;
            selected[b>>3]|=1u<<(b&7);triangles+=s->batch[b].n_idx/3;
        }
        if(triangles!=target->original)goto done;
        count+=o->n_batch;objects++;
        if(target->triangles+64u>capacity)capacity=target->triangles+64u;
    }
    if(!count)goto done;
    /* A batch descriptor shared by another object cannot change secretly. */
    for(unsigned i=0;i<s->h->n_obj;i++) {
        unsigned t;
        for(t=0;t<sizeof native_mesh_targets/sizeof *native_mesh_targets;t++)
            if(native_mesh_targets[t].stage==stage && native_mesh_targets[t].object==i)break;
        if(t<sizeof native_mesh_targets/sizeof *native_mesh_targets)continue;
        const JgsObj *o=s->obj+i;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)
            if(native_mesh_selected(selected,b))goto done;
    }
    plans=calloc(count,sizeof *plans);stack=malloc(capacity*sizeof *stack);
    if(!plans || !stack)goto done;
    unsigned at=0;
    for(unsigned t=0;t<sizeof native_mesh_targets/sizeof *native_mesh_targets;t++) {
        const struct NativeMeshTarget *target=native_mesh_targets+t;
        if(target->stage!=stage)continue;
        const JgsObj *o=s->obj+target->object;unsigned triangles=0;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {
            NativeMeshPlan *p=plans+at++;p->batch=b;
            if(!native_mesh_reconstruct(s,p,stack,target->triangles+64u))goto done;
            triangles+=p->nidx/3;
            asset_progress();
        }
        if(triangles!=target->triangles)goto done;
    }
    for(unsigned i=0;i<count;i++)
        if(!native_mesh_reserve(s,selected,plans,count,i,0) ||
           !native_mesh_reserve(s,selected,plans,count,i,1))goto done;
    /* No resident bytes or caches change until ALL meshes validate and
       ALL output spans are proven exclusive. Failure keeps the old bank. */
    gfx_wait_idle();stage_forget_commands();stage_prepared_forget();visibility_selection.valid=0;
    for(unsigned i=0;i<count;i++) {
        NativeMeshPlan *p=plans+i;JgsBatch *b=s->batch+p->batch;
        out[0]+=b->n_idx/3;out[1]+=p->nidx/3;out[2]+=b->n_vert;out[3]+=p->nvert;
        memcpy(p->dest_vertices,p->vertices,p->nvert*sizeof *p->vertices);
        memcpy(p->dest_indices,p->indices,p->nidx*sizeof *p->indices);
        b->vert_off=p->vert_off;b->idx_off=p->idx_off;b->n_vert=p->nvert;b->n_idx=p->nidx;
        if(s->geometry)s->geometry[p->batch]=(StageBatchGeometry){p->dest_vertices,p->dest_indices};
    }
    s->native_mesh_batches=selected;selected=NULL;
    for(unsigned i=0;i<count;i++)if(s->batch_bounds)
        s->batch_bounds[plans[i].batch]=clip_group_bound(s,s->batch+plans[i].batch,0,plans[i].nidx,NULL);
    if(visibility_owner==s->base) {
        free(visibility_batch_extents);visibility_batch_extents=NULL;visibility_batch_count=0;
        visibility_prepare_batches(s);
    }
    free(s->clip_groups);s->clip_groups=NULL;s->group_bounds=NULL;s->group_boxes=NULL;s->clip_group_bytes=0;
    prepare_clip_groups(s);
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    cache_commands(s);
#endif
    sceKernelDcacheWritebackAll();out[4]=objects;out[5]=count;result=1;
done:
    if(plans)for(unsigned i=0;i<count;i++){free(plans[i].vertices);free(plans[i].indices);}
    free(plans);free(stack);free(selected);return result;
}

#include "stage_native_mesh_all.inc"
