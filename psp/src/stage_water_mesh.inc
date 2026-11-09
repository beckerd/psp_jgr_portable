/* Restore the outdoor water's eight authored faces from existing prepared
   banks. The converter emits longest-edge subdivisions depth first, split
   across 60,000-index packets. A small stack reverses adjacent bisections
   across that packet boundary. No source positions/UVs are embedded here.

   Only verified midpoints disappear; endpoints, winding, the central hole,
   material and animated texture survive. Float UVs span >80 repeats, hence
   the 1e-5 midpoint allowance (less than .001 texel at 64x64). This runs once
   after sidecar/task validation. Moving views use the ordinary CPU clipper
   to keep the large triangles inside the PSP GE guard range. */
typedef struct {JgsVert v[3];} WaterTriangle;
static int water_merge(const WaterTriangle *a,const WaterTriangle *b,WaterTriangle *out)
{
    JgsVert v[6];unsigned short indices[6]={0,1,2,3,4,5},merged[3];
    memcpy(v,a->v,sizeof a->v);memcpy(v+3,b->v,sizeof b->v);
    /* Packet-local vertex numbers differ across the split. Match complete
       attributes, so UV seams or differently coloured edges cannot weld. */
    for(unsigned i=0;i<6;i++)for(unsigned j=0;j<i;j++)
        if(!memcmp(v+i,v+j,sizeof *v)){indices[i]=indices[j];break;}
    if(!city_mesh_merge_limits(v,indices,indices+3,merged,20000.,1e-5))return 0;
    for(unsigned i=0;i<3;i++)out->v[i]=v[merged[i]];
    return 1;
}
int stage_reduce_water_mesh(Stage *s,unsigned out[4])
{
    memset(out,0,4*sizeof *out);
    if(stage_has_authored_geometry(s))return 1;
    if(!s || !s->h || source_render.owner!=s || !source_render.h ||
       source_render.h->stage!=2 || source_render.h->near_objects!=1051 ||
       water_surface.owner!=s || s->h->n_obj<=261)return 0;
    JgsObj *o=s->obj+261;
    if(o->flags || o->pad || o->n_batch!=2 || o->first_batch>=s->h->n_batch ||
       s->h->n_batch-o->first_batch<2 || stage_object_instance(s,261))return 0;
    JgsBatch *first=s->batch+o->first_batch,*second=first+1;
    for(unsigned i=0;i<2;i++) {
        const JgsBatch *b=first+i;
        if(b->tex!=60 || b->flags!=9 || b->n_vert<8 || b->n_idx<24 ||
           !group_batch_indices_valid(s,b))return 0;
        out[0]+=b->n_idx/3;out[2]+=b->n_vert;
    }
    /* The packer shares short index prefixes with unrelated meshes. Use
       the retired TAIL of the first packet, and certify both write ranges
       against every other batch before touching any resident bytes. */
    JgsVert *dest=(JgsVert *)stage_batch_vertices(s,first);
    unsigned offset=first->n_idx-24;
    unsigned short *indices=(unsigned short *)stage_batch_indices(s,first)+offset;
    for(unsigned b=0;b<s->h->n_batch;b++)if(b!=o->first_batch) {
        const JgsBatch *other=s->batch+b;
        if(city_mesh_overlap(dest,8*sizeof *dest,stage_batch_vertices(s,other),other->n_vert*sizeof *dest) ||
           city_mesh_overlap(indices,24*sizeof *indices,stage_batch_indices(s,other),other->n_idx*sizeof *indices))return 0;
    }
    for(unsigned i=0;i<s->h->n_obj;i++)if(i!=261) {
        const JgsObj *other=s->obj+i;
        if(other->first_batch<o->first_batch+2 && other->first_batch+other->n_batch>o->first_batch)return 0;
    }
    WaterTriangle *stack=malloc(64*sizeof *stack);if(!stack)return 0;
    unsigned count=0,nvert=0;int result=0;
    JgsVert compact[8];unsigned short compact_indices[24];
    for(unsigned b=0;b<2;b++) {
        const JgsBatch *batch=first+b;const JgsVert *v=stage_batch_vertices(s,batch);
        const unsigned short *ix=stage_batch_indices(s,batch);
        for(unsigned i=0;i<batch->n_idx;i+=3) {
            if(count==64)goto done;
            for(unsigned k=0;k<3;k++) {
                if(ix[i+k]>=batch->n_vert)goto done;
                const JgsVert *p=v+ix[i+k];
                if(!isfinite(p->x) || !isfinite(p->y) || !isfinite(p->z) ||
                   !isfinite(p->u) || !isfinite(p->v) || p->y!=dest->y || p->color!=dest->color)goto done;
                stack[count].v[k]=*p;
            }
            count++;
            while(count>1) {
                WaterTriangle merged;
                if(!water_merge(stack+count-2,stack+count-1,&merged))break;
                stack[count-2]=merged;count--;
            }
        }
    }
    if(count!=8)goto done;
    for(unsigned i=0;i<24;i++) {
        const JgsVert *v=&stack[i/3].v[i%3];unsigned j;
        for(j=0;j<nvert;j++)if(!memcmp(v,compact+j,sizeof *v))break;
        if(j==nvert){if(nvert==8)goto done;compact[nvert++]=*v;}
        compact_indices[i]=(unsigned short)j;
    }
    if(nvert!=8)goto done;
    /* Commit only a complete restoration. Failed validation/allocation
       leaves the old geometry and every render cache untouched. */
    gfx_wait_idle();stage_forget_commands();stage_prepared_forget();visibility_selection.valid=0;
    memcpy(dest,compact,sizeof compact);memcpy(indices,compact_indices,sizeof compact_indices);
    first->idx_off+=offset;
    if(s->geometry)s->geometry[o->first_batch].indices=indices;
    first->n_vert=8;first->n_idx=24;second->n_vert=second->n_idx=0;o->n_batch=1;
    if(s->batch_bounds) {
        s->batch_bounds[o->first_batch]=clip_group_bound(s,first,0,24,NULL);
        s->batch_bounds[o->first_batch+1]=(StageBatchBound){0,0,0,INFINITY};
    }
    if(visibility_owner==s->base) {
        free(visibility_batch_extents);visibility_batch_extents=NULL;visibility_batch_count=0;
        visibility_prepare_batches(s);
    }
    free(s->clip_groups);s->clip_groups=NULL;s->group_bounds=NULL;s->group_boxes=NULL;s->clip_group_bytes=0;
    prepare_clip_groups(s);
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    cache_commands(s);
#endif
    sceKernelDcacheWritebackAll();out[1]=8;out[3]=8;result=1;
done:
    free(stack);return result;
}
