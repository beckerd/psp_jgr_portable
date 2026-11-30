/* Bounded streaming restoration for the complete secondary audit. Reuse
   free spans inside owned geometry allocations, but certify every write
   against all still-live batch descriptors. Each object commits only after
   its complete topology and destinations validate. No frame-time work. */
#include "stage_native_mesh_more.inc"
#define NATIVE_MESH_ARENAS 64
typedef struct {void *pointer;unsigned offset,count;} NativeMeshArena;
typedef struct {NativeMeshArena arena[2][NATIVE_MESH_ARENAS];unsigned count[2];unsigned short *order;unsigned order_count;} NativeMeshPool;
static void native_pool_add(NativeMeshPool *pool,int index,void *pointer,unsigned offset,unsigned count)
{
    if(!count)return;
    unsigned n=pool->count[index],at=0;
    unsigned unit=index ? sizeof(unsigned short):sizeof(JgsVert);
    for(unsigned i=0;i<n;i++) {
        uintptr_t p=(uintptr_t)pointer,a=(uintptr_t)pool->arena[index][i].pointer;
        if(p>=a && p+count*unit<=a+pool->arena[index][i].count*unit)return;
    }
    for(unsigned i=0;i<n;i++)if(pool->arena[index][i].pointer==pointer) {
        if(pool->arena[index][i].count>=count)return;
        memmove(pool->arena[index]+i,pool->arena[index]+i+1,(n-i-1)*sizeof(NativeMeshArena));n--;break;
    }
    while(at<n && pool->arena[index][at].count>=count)at++;
    if(at==NATIVE_MESH_ARENAS)return;
    if(n<NATIVE_MESH_ARENAS)n++;
    memmove(pool->arena[index]+at+1,pool->arena[index]+at,(n-at-1)*sizeof(NativeMeshArena));
    pool->arena[index][at]=(NativeMeshArena){pointer,offset,count};pool->count[index]=n;
}
static void native_pool_remember(Stage *s,NativeMeshPool *pool,const JgsObj *o)
{
    for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {
        const JgsBatch *batch=s->batch+b;
        native_pool_add(pool,0,(void *)stage_batch_vertices(s,batch),batch->vert_off,batch->n_vert);
        native_pool_add(pool,1,(void *)stage_batch_indices(s,batch),batch->idx_off,batch->n_idx);
    }
}
static Stage *native_sort_stage;
static uintptr_t native_range_start(Stage *s,unsigned reference)
{
    const JgsBatch *b=s->batch+(reference>>1);
    return (uintptr_t)((reference&1) ? (const void *)stage_batch_indices(s,b):(const void *)stage_batch_vertices(s,b));
}
static unsigned native_range_bytes(Stage *s,unsigned reference)
{
    const JgsBatch *b=s->batch+(reference>>1);
    return (reference&1) ? b->n_idx*sizeof(unsigned short):b->n_vert*sizeof(JgsVert);
}
static int native_range_compare(const void *a,const void *b)
{
    unsigned x=*(const unsigned short *)a,y=*(const unsigned short *)b;
    uintptr_t p=native_range_start(native_sort_stage,x),q=native_range_start(native_sort_stage,y);
    return p<q ? -1:p>q ? 1:(x>y)-(x<y);
}
static void native_order_remove(NativeMeshPool *pool,const JgsObj *o)
{
    unsigned out=0;
    for(unsigned i=0;i<pool->order_count;i++) {
        unsigned b=pool->order[i]>>1;
        if(b<o->first_batch || b>=o->first_batch+o->n_batch)pool->order[out++]=pool->order[i];
    }
    pool->order_count=out;
}
static void native_order_insert(Stage *s,NativeMeshPool *pool,const JgsObj *o)
{
    for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)for(unsigned kind=0;kind<2;kind++) {
        unsigned reference=b*2+kind,low=0,high=pool->order_count;uintptr_t p=native_range_start(s,reference);
        while(low<high){unsigned mid=(low+high)/2;uintptr_t q=native_range_start(s,pool->order[mid]);
            if(q<p || (q==p && pool->order[mid]<reference))low=mid+1;else high=mid;}
        memmove(pool->order+low+1,pool->order+low,(pool->order_count-low)*sizeof *pool->order);
        pool->order[low]=reference;pool->order_count++;
    }
}
static uintptr_t native_plan_gap(uintptr_t low,uintptr_t high,uintptr_t base,unsigned unit,
    unsigned need,NativeMeshPlan *plans,unsigned at,int index)
{
    low=base+((low-base+unit-1)/unit)*unit;
    while(low<=high && need<=high-low) {
        uintptr_t next=low;
        for(unsigned i=0;i<=at;i++)for(unsigned kind=0;kind<2;kind++) {
            if(i==at && (!index || kind))continue;
            uintptr_t p=(uintptr_t)(kind ? (void *)plans[i].dest_indices:(void *)plans[i].dest_vertices);
            unsigned bytes=kind ? plans[i].nidx*sizeof(unsigned short):plans[i].nvert*sizeof(JgsVert);
            if(bytes && low<p+bytes && p<low+need && p+bytes>next)next=p+bytes;
        }
        if(next==low)return low;
        low=base+((next-base+unit-1)/unit)*unit;
    }
    return 0;
}
static uintptr_t native_pool_gap(Stage *s,NativeMeshPool *pool,const JgsObj *o,NativeMeshArena region,
    unsigned region_unit,unsigned alignment,unsigned need,NativeMeshPlan *plans,unsigned at,int index)
{
    uintptr_t start=(uintptr_t)region.pointer,low=start,end=start+region.count*region_unit;
    /* A sorted union scan visits each occupied span once, rather than
       rescanning the bank for every small hole. Both data types participate. */
    for(unsigned i=0;i<pool->order_count && low<end;i++) {
        unsigned reference=pool->order[i],b=reference>>1;
        if(b>=o->first_batch && b<o->first_batch+o->n_batch)continue;
        uintptr_t p=native_range_start(s,reference);unsigned bytes=native_range_bytes(s,reference);
        if(!bytes || p+bytes<=low)continue;
        uintptr_t limit=p<end ? p:end;
        if(limit>low){uintptr_t found=native_plan_gap(low,limit,start,alignment,need,plans,at,index);if(found)return found;}
        if(p>=end)return 0;
        if(p+bytes>low)low=p+bytes;
    }
    return native_plan_gap(low,end,start,alignment,need,plans,at,index);
}
static int native_pool_reserve(Stage *s,NativeMeshPool *pool,const JgsObj *o,
    NativeMeshPlan *plans,unsigned at,int index)
{
    unsigned unit=index ? sizeof(unsigned short):sizeof(JgsVert);
    unsigned need=(index ? plans[at].nidx:plans[at].nvert)*unit;
    /* Preserve the packer's sharing when compact bytes already exist. */
    const void *bytes=index ? (const void *)plans[at].indices:(const void *)plans[at].vertices;
    for(unsigned b=0;b<s->h->n_batch;b++)if(b<o->first_batch || b>=o->first_batch+o->n_batch) {
        const JgsBatch *other=s->batch+b;unsigned available=(index ? other->n_idx:other->n_vert)*unit;
        const void *p=index ? (const void *)stage_batch_indices(s,other):(const void *)stage_batch_vertices(s,other);
        if(available<need || memcmp(p,bytes,need))continue;
        if(index){plans[at].dest_indices=(unsigned short *)p;plans[at].idx_off=other->idx_off;}
        else {plans[at].dest_vertices=(JgsVert *)p;plans[at].vert_off=other->vert_off;}
        return 1;
    }
    for(unsigned i=0;i<at;i++) {
        unsigned available=(index ? plans[i].nidx:plans[i].nvert)*unit;
        const void *p=index ? (const void *)plans[i].indices:(const void *)plans[i].vertices;
        if(available<need || memcmp(p,bytes,need))continue;
        if(index){plans[at].dest_indices=plans[i].dest_indices;plans[at].idx_off=plans[i].idx_off;}
        else {plans[at].dest_vertices=plans[i].dest_vertices;plans[at].vert_off=plans[i].vert_off;}
        return 1;
    }
    for(unsigned arena=0;arena<pool->count[index];arena++) {
        NativeMeshArena region=pool->arena[index][arena];
        uintptr_t found=native_pool_gap(s,pool,o,region,unit,unit,need,plans,at,index);
        if(!found)continue;
        unsigned offset=region.offset+(found-(uintptr_t)region.pointer)/unit;
        if(index){plans[at].dest_indices=(unsigned short *)found;plans[at].idx_off=offset;}
        else {plans[at].dest_vertices=(JgsVert *)found;plans[at].vert_off=offset;}
        return 1;
    }
    if(index)for(unsigned arena=0;arena<pool->count[0];arena++) {
        NativeMeshArena region=pool->arena[0][arena];
        uintptr_t found=native_pool_gap(s,pool,o,region,sizeof(JgsVert),4,need,plans,at,1);
        if(found){plans[at].dest_indices=(unsigned short *)found;plans[at].idx_off=s->batch[plans[at].batch].idx_off;return 1;}
    }
    return 0;
}
static int native_stream_batch(Stage *s,NativeMeshPlan *p,unsigned char *memory,unsigned capacity,unsigned *used,unsigned bank)
{
    const JgsBatch *b=s->batch+p->batch;
    if(!b->n_idx || b->n_idx%3 || !group_batch_indices_valid(s,b))return 0;
    NativeTriangle *stack=(void *)memory;unsigned count=0,floor=0,limit=capacity/sizeof *stack;
    /* Three original face boundaries are geometrically indistinguishable
       from converter midpoints. Retain those source-verified boundaries;
       no original vertex or triangle data is embedded here. */
    unsigned boundary=(bank==2 && p->batch==813 && b->n_idx==75) ? 66:
        (bank==5 && (p->batch==797 || p->batch==1841) && b->n_idx==36) ? 3:~0u;
    const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b);
    for(unsigned i=0;i<b->n_idx;i+=3) {
        if(i==boundary)floor=count;
        if(count==limit)return 0;
        for(unsigned k=0;k<3;k++) {
            if(ix[i+k]>=b->n_vert)return 0;
            const JgsVert *q=v+ix[i+k];
            if(!isfinite(q->x) || !isfinite(q->y) || !isfinite(q->z) || !isfinite(q->u) || !isfinite(q->v))return 0;
            stack[count].v[k]=*q;
        }
        count++;
        while(count>floor+1) {
            NativeTriangle parent;
            if(!native_mesh_merge(stack+count-2,stack+count-1,&parent))break;
            stack[count-2]=parent;count--;
        }
    }
    if(count*3*(sizeof(JgsVert)+sizeof(unsigned short))>capacity)return 0;
    p->vertices=(JgsVert *)stack;p->indices=(unsigned short *)(stack+count);p->nidx=count*3;
    for(unsigned i=0;i<p->nidx;i++) {
        JgsVert vertex=stack[i/3].v[i%3];unsigned j;
        for(j=0;j<p->nvert;j++)if(!memcmp(&vertex,p->vertices+j,sizeof vertex))break;
        if(j==p->nvert)p->vertices[p->nvert++]=vertex;
        p->indices[i]=(unsigned short)j;
    }
    unsigned short *indices=(unsigned short *)(p->vertices+p->nvert);
    memmove(indices,p->indices,p->nidx*sizeof *indices);p->indices=indices;
    *used=(p->nvert*sizeof(JgsVert)+p->nidx*sizeof(unsigned short)+3)&~3u;return 1;
}
static int native_stream_object(Stage *s,const struct NativeMeshTarget *target,NativeMeshPool *pool,
    NativeMeshPlan *plans,unsigned char *scratch,unsigned capacity,unsigned out[6])
{
    const JgsObj *o=s->obj+target->object;unsigned used=0,triangles=0;
    memset(plans,0,o->n_batch*sizeof *plans);
    for(unsigned i=0;i<o->n_batch;i++) {
        unsigned bytes;plans[i].batch=o->first_batch+i;
        if(!native_stream_batch(s,plans+i,scratch+used,capacity-used,&bytes,target->stage))return -1;
        used+=bytes;triangles+=plans[i].nidx/3;
    }
    if(triangles!=target->triangles)return 0;
    for(unsigned i=0;i<o->n_batch;i++) {
        if(!native_pool_reserve(s,pool,o,plans,i,0))return -2;
        if(!native_pool_reserve(s,pool,o,plans,i,1))return -3;
    }
    native_pool_remember(s,pool,o);native_order_remove(pool,o);
    for(unsigned i=0;i<o->n_batch;i++) {
        NativeMeshPlan *p=plans+i;JgsBatch *b=s->batch+p->batch;
        out[0]+=b->n_idx/3;out[1]+=p->nidx/3;out[2]+=b->n_vert;out[3]+=p->nvert;out[5]++;
        memcpy(p->dest_vertices,p->vertices,p->nvert*sizeof *p->vertices);
        memcpy(p->dest_indices,p->indices,p->nidx*sizeof *p->indices);
        b->vert_off=p->vert_off;b->idx_off=p->idx_off;b->n_vert=p->nvert;b->n_idx=p->nidx;
        if(s->geometry)s->geometry[p->batch]=(StageBatchGeometry){p->dest_vertices,p->dest_indices};
        if(s->native_mesh_indices)s->native_mesh_indices[p->batch]=
            p->dest_indices==s->idx+p->idx_off ? NULL:p->dest_indices;
        s->native_mesh_batches[p->batch>>3]|=1u<<(p->batch&7);
        if(s->batch_bounds)s->batch_bounds[p->batch]=clip_group_bound(s,b,0,b->n_idx,NULL);
    }
    native_order_insert(s,pool,o);out[4]++;return 1;
}
static void native_stream_refresh(Stage *s)
{
    if(visibility_owner==s->base) {
        free(visibility_batch_extents);visibility_batch_extents=NULL;visibility_batch_count=0;
        visibility_prepare_batches(s);
    }
    free(s->clip_groups);s->clip_groups=NULL;s->group_bounds=NULL;s->group_boxes=NULL;s->clip_group_bytes=0;
    prepare_clip_groups(s);
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    cache_commands(s);
#endif
    sceKernelDcacheWritebackAll();
}
int stage_restore_native_mesh(Stage *s,unsigned out[6])
{
    memset(out,0,6*sizeof *out);
    if(stage_has_authored_geometry(s))return 1;
    if(!s || !s->h || source_render.owner!=s || !source_render.h || s->native_mesh_batches || s->mesh_reduced)return 0;
    unsigned stage=source_render.h->stage,max_triangles=0,max_batches=0,wanted=0;
    for(unsigned i=0;i<sizeof native_mesh_more_targets/sizeof *native_mesh_more_targets;i++) {
        const struct NativeMeshTarget *t=native_mesh_more_targets+i;if(t->stage!=stage)continue;
        if(t->object>=s->h->n_obj || !t->record || t->record>source_render.h->records)return 0;
        const JgsObj *o=s->obj+t->object;
        if(o->pad!=t->record || o->flags!=t->flags || o->n_batch!=t->batches ||
           o->first_batch>s->h->n_batch || o->n_batch>s->h->n_batch-o->first_batch ||
           source_render.record[t->record-1].source!=t->source || stage_object_instance(s,t->object))return 0;
        unsigned triangles=0;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)triangles+=s->batch[b].n_idx/3;
        if(triangles!=t->original)return 0;
        if(t->triangles>max_triangles)max_triangles=t->triangles;
        if(t->batches>max_batches)max_batches=t->batches;
        wanted++;
    }
    if(!wanted)return stage_restore_primary_mesh(s,out);
    NativeMeshPool *pool=calloc(1,sizeof *pool);if(!pool)return 0;
    /* Whole owned allocations retain all holes, including those released
       by many small aliases. Pages never coalesce across allocations. */
    if(s->vert || s->vertex_data)native_pool_add(pool,0,s->vertex_data ? (void *)s->vertex_data:(void *)s->vert,0,s->h->n_vert);
    if(s->idx || s->index_data)native_pool_add(pool,1,s->index_data ? (void *)s->index_data:(void *)s->idx,0,s->h->n_idx);
    for(StageGeometryPage *p=s->geometry_pages;p;p=p->next)
        native_pool_add(pool,p->kind,(unsigned char *)p+64,p->offset,p->count);
    for(unsigned i=0;i<sizeof native_mesh_targets/sizeof *native_mesh_targets;i++)
        if(native_mesh_targets[i].stage==stage)native_pool_remember(s,pool,s->obj+native_mesh_targets[i].object);
    /* Rebuilt after restoration; release these optional bounds before
       scratch allocation, especially in the small title-screen heap. */
    stage_prepared_forget();
    free(s->clip_groups);s->clip_groups=NULL;s->group_bounds=NULL;s->group_boxes=NULL;s->clip_group_bytes=0;
    if(!stage_restore_primary_mesh(s,out)){free(pool);native_stream_refresh(s);return 0;}
    unsigned capacity=(max_triangles+64)*78+max_batches*4;
    free(s->clip_groups);s->clip_groups=NULL;s->group_bounds=NULL;s->group_boxes=NULL;s->clip_group_bytes=0;
    unsigned char *scratch=malloc(capacity);NativeMeshPlan *plans=calloc(max_batches,sizeof *plans);
    if(!s->geometry)s->native_mesh_indices=calloc(s->h->n_batch,sizeof *s->native_mesh_indices);
    if(!scratch || !plans || (!s->geometry && !s->native_mesh_indices)){
        free(pool);free(scratch);free(plans);native_stream_refresh(s);return 0;
    }
    pool->order=malloc(s->h->n_batch*2*sizeof *pool->order);
    if(!pool->order || s->h->n_batch>32767){free(pool->order);free(pool);free(scratch);free(plans);native_stream_refresh(s);return 0;}
    pool->order_count=s->h->n_batch*2;
    for(unsigned i=0;i<pool->order_count;i++)pool->order[i]=i;
    native_sort_stage=s;qsort(pool->order,pool->order_count,sizeof *pool->order,native_range_compare);
    gfx_wait_idle();stage_forget_commands();stage_prepared_forget();visibility_selection.valid=0;
    unsigned completed=0;
    for(unsigned pass=0;pass<2;pass++) {
        unsigned before=completed;
        for(unsigned i=0;i<sizeof native_mesh_more_targets/sizeof *native_mesh_more_targets;i++) {
            const struct NativeMeshTarget *t=native_mesh_more_targets+i;if(t->stage!=stage)continue;
            if(native_mesh_selected(s->native_mesh_batches,s->obj[t->object].first_batch))continue;
            int result=native_stream_object(s,t,pool,plans,scratch,capacity,out);
            completed+=result>0;asset_progress();
#ifdef JGR_NATIVE_AUDIT
            if(pass==1 && result<=0)fprintf(stderr,"native failed stage=%u object=%u reason=%d\n",stage,t->object,result);
#endif
        }
        if(completed==wanted || completed==before)break;
    }
    JGR_GAME_TRACE("NATIVE_STREAM stage=%u objects=%u/%u scratch=%u redirects=%u\n",stage,completed,wanted,
        capacity+(unsigned)(max_batches*sizeof *plans+sizeof *pool+s->h->n_batch*2*sizeof *pool->order),
        s->native_mesh_indices ? (unsigned)(s->h->n_batch*sizeof *s->native_mesh_indices):0);
    free(pool->order);free(pool);free(scratch);free(plans);native_stream_refresh(s);return completed==wanted;
}
#include "stage_native_lights.inc"
int stage_restore_light_mesh(Stage *s,unsigned out[6])
{
    memset(out,0,6*sizeof *out);
    if(stage_has_authored_geometry(s))return 1;
    if(!s || !s->h || s->native_mesh_batches || s->h->n_obj!=47 || s->h->n_batch!=47 ||
       s->h->n_vert!=640 || s->h->n_idx!=1780 || s->h->n_tex!=2)return 0;
    for(unsigned i=0;i<sizeof native_light_targets/sizeof *native_light_targets;i++) {
        const struct NativeMeshTarget *t=native_light_targets+i;const JgsObj *o=s->obj+t->object;
        if(o->flags!=t->flags || o->pad || o->n_batch!=1 || o->first_batch>=47 ||
           s->batch[o->first_batch].n_idx!=t->original*3)return 0;
    }
    NativeMeshPool *pool=calloc(1,sizeof *pool);unsigned char *scratch=malloc(8192);NativeMeshPlan plan;
    unsigned char *selected=calloc(6,1);unsigned short **redirects=s->geometry ? NULL:calloc(47,sizeof *redirects);
    if(!pool || !scratch || !selected || (!s->geometry && !redirects)) {
        free(pool);free(scratch);free(selected);free(redirects);return 0;
    }
    pool->order=malloc(94*sizeof *pool->order);
    if(!pool->order){free(pool);free(scratch);free(selected);free(redirects);return 0;}
    if(s->vert || s->vertex_data)native_pool_add(pool,0,s->vertex_data ? (void *)s->vertex_data:(void *)s->vert,0,s->h->n_vert);
    if(s->idx || s->index_data)native_pool_add(pool,1,s->index_data ? (void *)s->index_data:(void *)s->idx,0,s->h->n_idx);
    for(StageGeometryPage *p=s->geometry_pages;p;p=p->next)native_pool_add(pool,p->kind,(unsigned char *)p+64,p->offset,p->count);
    pool->order_count=94;for(unsigned i=0;i<94;i++)pool->order[i]=i;
    native_sort_stage=s;qsort(pool->order,94,sizeof *pool->order,native_range_compare);
    s->native_mesh_batches=selected;s->native_mesh_indices=redirects;
    gfx_wait_idle();stage_forget_commands();stage_prepared_forget();
    unsigned restored=0;
    for(unsigned i=0;i<sizeof native_light_targets/sizeof *native_light_targets;i++)
        restored+=native_stream_object(s,native_light_targets+i,pool,&plan,scratch,8192,out)>0;
    free(pool->order);free(pool);free(scratch);native_stream_refresh(s);
    return restored==sizeof native_light_targets/sizeof *native_light_targets;
}
