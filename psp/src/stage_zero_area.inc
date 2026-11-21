/* Static buildings and items already store world-space float positions.
   Keep the packed index streams intact: a different placement can share
   the same indices but give its triangle a nonzero area. */
typedef struct StageFilteredIndices {
    struct StageFilteredIndices *next;
    unsigned count;
    unsigned short indices[];
} StageFilteredIndices;

static int city_triangle_collapsed(const JgsVert *v,const unsigned short ix[3])
{
    const JgsVert *a=v+ix[0],*b=v+ix[1],*c=v+ix[2];
    /* No tolerance. The ordinary single-precision test rejects most faces
       cheaply. Confirm candidates in double to retain even very thin art. */
    if((b->x-a->x)*(c->z-a->z)!=(b->z-a->z)*(c->x-a->x))return 0;
    double abx=(double)b->x-a->x,aby=(double)b->y-a->y,abz=(double)b->z-a->z;
    double acx=(double)c->x-a->x,acy=(double)c->y-a->y,acz=(double)c->z-a->z;
    return abx*acz==abz*acx && abx*acy==aby*acx && aby*acz==abz*acy;
}

static unsigned filter_city_batch(Stage *s,unsigned batch)
{
    JgsBatch *b=s->batch+batch;
    if(!b->n_idx || !group_batch_indices_valid(s,b))return 0;
    const JgsVert *v=stage_batch_vertices(s,b);
    const unsigned short *ix=stage_batch_indices(s,b);
    unsigned first=b->n_idx;
    for(unsigned i=0;i<b->n_idx;i+=3) {
        if(ix[i]>=b->n_vert || ix[i+1]>=b->n_vert || ix[i+2]>=b->n_vert)return 0;
        if(first==b->n_idx && city_triangle_collapsed(v,ix+i))first=i;
    }
    if(first==b->n_idx)return 0;
    if(!s->geometry && !s->native_mesh_indices) {
        s->native_mesh_indices=calloc(s->h->n_batch,sizeof *s->native_mesh_indices);
        if(!s->native_mesh_indices)return 0;
    }
    StageFilteredIndices *copy=malloc(sizeof *copy+b->n_idx*sizeof *ix);
    if(!copy)return 0;
    memcpy(copy->indices,ix,first*sizeof *ix);
    unsigned count=first;
    for(unsigned i=first+3;i<b->n_idx;i+=3) {
        if(city_triangle_collapsed(v,ix+i))continue;
        memcpy(copy->indices+count,ix+i,3*sizeof *ix);count+=3;
    }
    /* Repeated placements frequently produce identical filtered topology. */
    StageFilteredIndices *existing=s->filtered_indices;
    while(existing && (existing->count!=count || memcmp(existing->indices,copy->indices,count*sizeof *ix)))
        existing=existing->next;
    if(existing){free(copy);copy=existing;}
    else {copy->count=count;copy->next=s->filtered_indices;s->filtered_indices=copy;}
    if(s->native_mesh_indices)s->native_mesh_indices[batch]=copy->indices;
    else s->geometry[batch].indices=copy->indices;
    unsigned removed=(b->n_idx-count)/3;
    b->n_idx=count;
    /* A shorter index run fits its existing group slots. Refit only this
       batch, preserving the memory budget and bounds of every other one. */
    if(s->clip_groups && s->clip_groups[batch]!=~0u) {
        unsigned entry=s->clip_groups[batch];
        write_batch_clip_groups(s,b,entry&~STAGE_CLIP_REFINED,!!(entry&STAGE_CLIP_REFINED));
    }
    return removed;
}

unsigned stage_remove_zero_area(Stage *s)
{
    if(source_render.owner!=s || !source_render.h || source_render.h->stage!=1)return 0;
    unsigned removed=0;
    for(unsigned i=0;i<s->h->n_obj;i++) {
        const JgsObj *o=s->obj+i;
        if(!o->pad || o->pad>source_render.h->records || stage_object_instance(s,i))continue;
        unsigned kind=source_render.record[o->pad-1].kind;
        if(kind!=4 && kind!=5)continue;
        for(unsigned j=0;j<o->n_batch;j++)removed+=filter_city_batch(s,o->first_batch+j);
    }
    if(removed) {
        /* Vertex extents still bound every remaining triangle. Only indexed
           clip groups and cached GE packets depend on the compacted runs. */
        stage_prepared_forget();
        visibility_selection.valid=0;
        stage_frustum_forget();
        point_cache_clear(s);
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
        if(command_owner==s)cache_commands(s);
#endif
        sceKernelDcacheWritebackAll();
    }
    return removed;
}
