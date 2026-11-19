/* Load real JRS/JVO banks. The repaired alternates must preserve thresholds,
   UV/color/topology, conservative bounds, and the other 4,890 records. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
int main(int argc,char **argv)
{
    assert(argc==16);unsigned changes=0,records_checked=0;
    const char *output=getenv("JGR_TEST_GRAFFITI_LOD_DUMP");FILE *dump=output ? fopen(output,"wb"):NULL;
    if(output)assert(dump);
    for(unsigned pair=0;pair<5;pair++) {
        Stage s={0};load(&s,argv[1+pair*3]);
        FILE *f=fopen(argv[2+pair*3],"rb");assert(f);
        fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
        unsigned char *raw=malloc(bytes);assert(raw && fread(raw,1,bytes,f)==(size_t)bytes);fclose(f);
        const StageRenderHeader *h=(const void *)raw;
        const StageRenderRecord *original=(const void *)(raw+sizeof *h+h->sectors*16);
        assert(!stage_render_load(&s,argv[2+pair*3]));stage_set_source_rendering(0,1,0);
        unsigned corrected=h->stage==1 || h->stage==3 ? 2:0;
        assert(stage_apply_graffiti_backings(&s)==0);
        if(h->stage==1) {
            assert(!stage_render_object(&s,s.obj+395));
            for(unsigned i=0;i<h->near_objects;i++)if(i!=395 && !s.obj[i].pad)
                assert(stage_render_object(&s,s.obj+i));
        }
        assert(!stage_visibility_load(&s,argv[3+pair*3]));
        prepare_clip_groups(&s);
        unsigned n=s.h->n_vert;JgsVert *old=malloc(n*sizeof *old);assert(old);
        memcpy(old,s.vert,n*sizeof *old);
        assert(stage_apply_graffiti_backings(&s)==(int)corrected);
        unsigned key=visibility_hash(2166136261u,s.vert,n*sizeof *old);
        assert(stage_apply_graffiti_backings(&s)==(int)corrected);
        assert(key==visibility_hash(2166136261u,s.vert,n*sizeof *old));
        assert(!memcmp(raw,source_render.data,bytes));
        for(unsigned bi=0;bi<s.h->n_batch;bi++) {
            const JgsBatch *b=s.batch+bi;const JgsVert *v=stage_batch_vertices(&s,b);
            if(!memcmp(v,old+b->vert_off,b->n_vert*sizeof *old))continue;
            assert((h->stage==1 && (bi==4422 || bi==4501)) || (h->stage==3 && (bi==3197 || bi==3212)));
            const StageBatchBound *bb=s.batch_bounds+bi;unsigned oi=bi==4422 ? 1838:bi==4501 ? 1867:bi==3197 ? 1908:1923;
            const StageBox *box=(const void *)(visibility_arena+sizeof(StageVisibilityHeader));
            for(unsigned j=0;j<b->n_vert;j++) {
                assert(!memcmp(v+j,old+b->vert_off+j,offsetof(JgsVert,x)));
                float *xyz=(float *)&v[j].x;
                assert(hypotf(hypotf(xyz[0]-s.obj[oi].cx,xyz[1]-s.obj[oi].cy),xyz[2]-s.obj[oi].cz)<=s.obj[oi].r+.01f);
                assert(hypotf(hypotf(xyz[0]-bb->cx,xyz[1]-bb->cy),xyz[2]-bb->cz)<=bb->r+.01f);
                for(unsigned k=0;k<3;k++)assert(fabsf(xyz[k]-box[oi].center[k])<=box[oi].extent[k]+.001f);
            }
            if(dump) {
                unsigned head[3]={h->stage,bi,b->n_vert};
                assert(fwrite(head,sizeof head,1,dump)==1 && fwrite(v,sizeof *v,b->n_vert,dump)==b->n_vert);
            }
        }
        free(old);
        for(unsigned i=0;i<h->records;i++) {
            records_checked++;int slot=stage_graffiti_lod_slot(h->stage,h->key,i+1);
            assert(stage_graffiti_lod_slot(h->stage,h->key^1u,i+1)<0);
            if(slot<0)continue;
            const StageRenderRecord *r=original+i;assert(r->lod2>0.f);changes++;
            float eye[3]={r->position[0],r->position[1],r->position[2]},forward[3]={-1,0,0};
            for(unsigned far=0;far<2;far++) {
                eye[0]=r->position[0]+sqrtf(r->lod2)+(far ? 1.f:-1.f);
                stage_render_view(&s,eye,forward,1.5f,eye);stage_render_prepare(&s);
                assert(source_render.choice[i]==1+far);
                for(unsigned o=r->near_first;o<r->near_first+r->near_count;o++)assert(stage_render_object(&s,s.obj+o)==!far);
                for(unsigned o=r->far_first;o<r->far_first+r->far_count;o++)assert(stage_render_object(&s,s.obj+o)==far);
            }
        }
        free(raw);stage_free(&s);
    }
    if(dump)fclose(dump);assert(changes==4);
    printf("graffiti LOD checks passed: %u original records identical, four restored switches, invalid-key and repeat-load guards, bounds, UV/color and task ownership verified\n",records_checked);
    return 0;
}
