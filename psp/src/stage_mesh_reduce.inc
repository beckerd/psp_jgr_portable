/* Optional aggressive geometry build. No alternate mesh, allocation or
   selection in the frame loop. Preserve all metadata identities and bounds:
   run only after original banks, sign offsets and task bindings validate. */
#include "city_mesh_reduce.h"
static int city_mesh_overlap(const void *a,unsigned na,const void *b,unsigned nb)
{
    uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
    return na && nb && x<y+nb && y<x+na;
}
void stage_reduce_city_mesh(Stage *s,unsigned out[6])
{
    memset(out,0,6*sizeof *out);
    if(stage_has_authored_geometry(s))return;
#if JGR_CITY_MESH_REDUCE
    if(!s || !s->h || source_render.owner!=s || !source_render.h || s->mesh_reduced)return;
    unsigned char *admit=calloc(s->h->n_batch,1);if(!admit)return;
    for(unsigned i=0;i<s->h->n_obj;i++) {
        const JgsObj *o=s->obj+i;
        int eligible=o->pad && o->pad<=source_render.h->records && !(o->flags&~JGS_O_FAR) &&
            source_render.record[o->pad-1].kind<6;
        for(unsigned j=0;j<o->n_batch;j++)admit[o->first_batch+j]|=eligible ? 1:2;
    }
    if(sign_offset_owner==s && sign_offset_set)
        for(unsigned i=0;i<sign_offset_set->count;i++)admit[sign_offset_set->records[i].batch]|=2;
    for(unsigned i=0;i<s->h->n_batch;i++) {
        const JgsBatch *b=s->batch+i;
        if(stage_batch_alpha(s,b) || stage_water_texture(s,b->tex))admit[i]|=2;
        if(s->native_mesh_batches && (s->native_mesh_batches[i>>3]&(1u<<(i&7))))admit[i]|=2;
        out[0]+=b->n_idx/3;out[2]+=b->n_vert;
    }
    gfx_wait_idle();stage_forget_commands();stage_prepared_forget();visibility_selection.valid=0;
    free(s->clip_groups);s->clip_groups=NULL;s->group_bounds=NULL;s->group_boxes=NULL;s->clip_group_bytes=0;
    /* Optional scratch improves CPU classification as well as GE work.
       Failure still permits allocation-free triangle reduction. */
    unsigned short *scratch=malloc(32768);
    for(unsigned i=0;i<s->h->n_batch;i++) {
        JgsBatch *b=s->batch+i;if(admit[i]!=1 || b->n_idx<6)continue;
        JgsVert *v=(JgsVert *)stage_batch_vertices(s,b);
        unsigned short *ix=(unsigned short *)stage_batch_indices(s,b);
        unsigned nv=b->n_vert,ni=b->n_idx;int safe=1,vertex_safe=1,shared_vertices=1;
        for(unsigned j=0;j<s->h->n_batch;j++)if(j!=i) {
            const JgsBatch *a=s->batch+j;const JgsVert *av=stage_batch_vertices(s,a);
            const unsigned short *ai=stage_batch_indices(s,a);
            if(city_mesh_overlap(ix,ni*2u,ai,a->n_idx*2u)) {
                if(j<i || ix!=ai || ni!=a->n_idx || admit[j]!=1){safe=0;break;}
                if(v!=av || nv!=a->n_vert)shared_vertices=0;
            }
            if(city_mesh_overlap(v,nv*sizeof *v,av,a->n_vert*sizeof *v) &&
               (v!=av || nv!=a->n_vert || ix!=ai || ni!=a->n_idx || admit[j]!=1))vertex_safe=0;
        }
        if(!safe){out[5]++;continue;}
        unsigned reduced;
        if(shared_vertices)reduced=city_mesh_reduce_indices(v,nv,ix,ni);
        else {
            /* The asset packer shares topology across different meshes.
               Certify the same reduction for EVERY owner before changing
               that common stream; a rejected owner keeps all originals. */
            if(!scratch || ni>8192){out[5]++;continue;}
            memcpy(scratch,ix,ni*2u);reduced=city_mesh_reduce_indices(v,nv,scratch,ni);
            if(reduced==ni)continue;
            for(unsigned j=i+1;j<s->h->n_batch;j++) {
                const JgsBatch *a=s->batch+j;if(stage_batch_indices(s,a)!=ix)continue;
                memcpy(scratch+8192,ix,ni*2u);
                unsigned other=city_mesh_reduce_indices(stage_batch_vertices(s,a),a->n_vert,scratch+8192,ni);
                if(other!=reduced || memcmp(scratch,scratch+8192,reduced*2u)){safe=0;break;}
            }
            if(!safe){out[5]++;continue;}
            memcpy(ix,scratch,reduced*2u);
        }
        if(reduced==ni)continue;
        unsigned vertices=nv;
        if(vertex_safe && shared_vertices) {
            unsigned short *map=ni-reduced>=nv ? ix+reduced:(nv<=16384 ? scratch:NULL);
            if(map)vertices=city_mesh_compact_vertices(v,nv,ix,reduced,map);
        }
        for(unsigned j=i;j<s->h->n_batch;j++) {
            JgsBatch *a=s->batch+j;
            if(stage_batch_indices(s,a)==ix){a->n_idx=(unsigned short)reduced;if(shared_vertices)a->n_vert=(unsigned short)vertices;out[4]++;}
        }
    }
    free(scratch);free(admit);prepare_clip_groups(s);s->mesh_reduced=1;
    for(unsigned i=0;i<s->h->n_batch;i++){out[1]+=s->batch[i].n_idx/3;out[3]+=s->batch[i].n_vert;}
    /* Rebuild persistent GE counts/addresses after the one-time mutation. */
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    cache_commands(s);
#endif
    sceKernelDcacheWritebackAll();
#else
    (void)s;
#endif
}
