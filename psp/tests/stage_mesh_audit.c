/* Read-only host inventory of the actual runtime mesh and a dry reversal
   of converter subdivision. A dry count is NOT proof of native topology;
   city_mesh_audit.py checks it against independent source triangles. */
#define JGR_CITY_MESH_REDUCE 1
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"
#include "citysky.h"
typedef struct {
    unsigned original,dry,original_batches;
    long offset;
    float low[3],high[3];
} MeshAudit;
static MeshAudit audit_original(Stage *s,unsigned object,FILE *dump)
{
    const JgsObj *o=s->obj+object;MeshAudit row={.original_batches=o->n_batch,.offset=ftell(dump)};
    for(unsigned k=0;k<3;k++){row.low[k]=INFINITY;row.high[k]=-INFINITY;}
    for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)row.original+=s->batch[b].n_idx/3;
    NativeTriangle *stack=malloc((row.original+1)*sizeof *stack);assert(stack);
    for(unsigned bi=o->first_batch;bi<o->first_batch+o->n_batch;bi++) {
        const JgsBatch *b=s->batch+bi;const JgsVert *v=stage_batch_vertices(s,b);
        const unsigned short *ix=stage_batch_indices(s,b);unsigned count=0;
        for(unsigned i=0;i<b->n_idx;i+=3) {
            assert(i+2<b->n_idx);
            for(unsigned k=0;k<3;k++) {
                assert(ix[i+k]<b->n_vert);stack[count].v[k]=v[ix[i+k]];
                float p[3];stage_instance_point(stage_object_instance(s,object),v+ix[i+k],p);
                for(unsigned d=0;d<3;d++){row.low[d]=fminf(row.low[d],p[d]);row.high[d]=fmaxf(row.high[d],p[d]);}
            }
            count++;
            while(!stage_has_authored_geometry(s) && count>1) {
                NativeTriangle parent;if(!native_mesh_merge(stack+count-2,stack+count-1,&parent))break;
                stack[count-2]=parent;count--;
            }
        }
        /* Native source comparisons use world-space positions. */
        if(stage_object_instance(s,object))for(unsigned i=0;i<count;i++)for(unsigned k=0;k<3;k++) {
            float p[3];stage_instance_point(stage_object_instance(s,object),stack[i].v+k,p);
            stack[i].v[k].x=p[0];stack[i].v[k].y=p[1];stack[i].v[k].z=p[2];
        }
        assert(fwrite(stack,sizeof *stack,count,dump)==count);row.dry+=count;
    }
    if(!row.original)for(unsigned k=0;k<3;k++)row.low[k]=row.high[k]=0;
    free(stack);return row;
}
int main(int argc,char **argv)
{
    assert(argc==3);char path[1024];
    load_numbers(argv[1],"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(argv[1],"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(argv[1],"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    const unsigned stages[]={1,2,3,5,6};
    for(unsigned at=0;at<5;at++) {
        unsigned id=stages[at];Stage s={0};snprintf(path,sizeof path,"%s/stage%u.jgs",argv[1],id);load(&s,path);
        strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
        strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));
        if(!stage_has_authored_geometry(&s))stage_apply_sign_offsets(&s);
        assert(!citysky_bind_stage(&s,id));
        snprintf(path,sizeof path,"%s/stage%u-native.bin",argv[2],id);FILE *dump=fopen(path,"wb");assert(dump);
        MeshAudit *rows=calloc(s.h->n_obj,sizeof *rows);assert(rows);
        for(unsigned i=0;i<s.h->n_obj;i++)rows[i]=audit_original(&s,i,dump);
        assert(!fclose(dump));unsigned mesh[6],water[4];
        if(stage_has_authored_geometry(&s))stage_apply_sign_offsets(&s);
        assert(stage_restore_native_mesh(&s,mesh));stage_reduce_city_mesh(&s,mesh);
        if(id==2)assert(stage_reduce_water_mesh(&s,water));
        for(unsigned i=0;i<s.h->n_obj;i++) {
            const JgsObj *o=s.obj+i;const MeshAudit *row=rows+i;
            const StageRenderRecord *r=o->pad ? source_render.record+o->pad-1:NULL;
            unsigned current=0,alpha=0,native=0,signs=0;
            for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {
                current+=s.batch[b].n_idx/3;if(stage_batch_alpha(&s,s.batch+b))alpha+=s.batch[b].n_idx/3;
                native+=s.native_mesh_batches && native_mesh_selected(s.native_mesh_batches,b)!=0;
            }
            if(sign_offset_owner==&s && sign_offset_set)
                for(unsigned k=0;k<sign_offset_set->count;k++) {
                    unsigned b=sign_offset_set->records[k].batch;
                    signs+=b>=o->first_batch && b<o->first_batch+o->n_batch;
                }
            printf("{\"stage\":%u,\"object\":%u,\"original\":%u,\"current\":%u,\"dry\":%u,\"dry_offset\":%ld,"
                "\"alpha\":%u,\"flags\":%u,\"record\":%u,\"first\":%u,\"batches\":%u,\"restored_batches\":%u,\"sign_batches\":%u,"
                "\"kind\":%u,\"sector\":%u,\"source\":%u,\"near_first\":%u,\"lod2\":%.9g,"
                "\"bounds\":[[%.9g,%.9g,%.9g],[%.9g,%.9g,%.9g]]}\n",
                id,i,row->original,current,row->dry,row->offset,alpha,o->flags,o->pad,o->first_batch,row->original_batches,native,signs,
                r?r->kind:99,r?r->sector:999,r?r->source:0,r?r->near_first:0,r?r->lod2:0,
                row->low[0],row->low[1],row->low[2],row->high[0],row->high[1],row->high[2]);
        }
        free(rows);stage_free(&s);
    }
    return 0;
}
