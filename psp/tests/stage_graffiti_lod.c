/* Actual JRS loader: only four reviewed thresholds may change. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");
int main(int argc,char **argv)
{
    assert(argc==11);unsigned changes=0,records_checked=0;
    for(unsigned pair=0;pair<5;pair++) {
        Stage s={0};load(&s,argv[1+pair*2]);
        FILE *f=fopen(argv[2+pair*2],"rb");assert(f);
        fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
        unsigned char *raw=malloc(bytes);assert(raw && fread(raw,1,bytes,f)==(size_t)bytes);fclose(f);
        const StageRenderHeader *h=(const void *)raw;
        const StageRenderRecord *original=(const void *)(raw+sizeof *h+h->sectors*16);
        assert(!stage_render_load(&s,argv[2+pair*2]));
        assert(!memcmp(raw,source_render.data,sizeof *h+h->sectors*16));
        stage_set_source_rendering(0,1,0);
        for(unsigned i=0;i<h->records;i++) {
            int expected=(h->stage==1 && (i+1==927 || i+1==942)) ||
                         (h->stage==3 && (i+1==236 || i+1==251));
            StageRenderRecord want=original[i];if(expected){assert(want.lod2>0);want.lod2=0;changes++;}
            assert(!memcmp(&want,source_render.record+i,sizeof want));records_checked++;
            assert(!stage_graffiti_keep_near(h->stage,h->key^1u,i+1));
            if(!expected)continue;
            float eye[3]={want.position[0]+1000,want.position[1],want.position[2]},forward[3]={-1,0,0};
            stage_render_view(&s,eye,forward,1.5f,eye);stage_render_prepare(&s);
            assert(source_render.choice[i]==1);
            for(unsigned o=want.near_first;o<want.near_first+want.near_count;o++)assert(stage_render_object(&s,s.obj+o));
            for(unsigned o=want.far_first;o<want.far_first+want.far_count;o++)assert(!stage_render_object(&s,s.obj+o));
            /* Restoring the original threshold selects the rejected coarse
               mesh at the SAME camera: the exercised path is the live LOD. */
            ((StageRenderRecord *)source_render.record)[i].lod2=original[i].lod2;
            stage_render_prepare(&s);assert(source_render.choice[i]==2);
            ((StageRenderRecord *)source_render.record)[i].lod2=0;
        }
        stage_render_forget(&s);free(raw);free(s.object_passes);free(s.batch_bounds);free(s.base);
    }
    assert(changes==4);
    printf("graffiti LOD checks passed: %u actual records; four thresholds changed, unrelated records identical, wrong keys rejected, near/far selection verified\n",records_checked);
    return 0;
}
