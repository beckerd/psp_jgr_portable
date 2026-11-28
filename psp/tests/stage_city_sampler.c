/* Generated-bank observations are hashes of sampler decisions only.
   They cover both detail levels and all textured and flat material slots. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

static unsigned check_bank(const char *path,unsigned expected)
{
    Stage s={0};load(&s,path);
    char side[1024];assert(strlen(path)<sizeof side);
    strcpy(side,path);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
    if(!expected)expected=source_render.h->key==0xb2f38b65u ? 0x9eb80864u:0x24cfc474u;
    unsigned hash=2166136261u;
    for(unsigned i=0;i<s.h->n_batch;i++) {
        const JgsBatch *b=s.batch+i;
        unsigned mode=stage_sampler_mode(&s,b);hash=(hash^mode)*16777619u;
        if(!b->n_idx || b->flags&JGS_B_NOTEX)continue;
        int key=stage_sampler_key(&s,b),current=-1;
        stage_bind_material(&s,key,&current);
        assert(current==key && stage_sampler_texture(&s,(unsigned)key)==b->tex);
        assert(gu.wrap_u==((mode&2)?GU_CLAMP:GU_REPEAT));
        assert(gu.wrap_v==((mode&1)?GU_CLAMP:GU_REPEAT));
        unsigned uploads=s.texswitch;
        int other=key^(2*STAGE_SAMPLER_STRIDE);
        stage_bind_material(&s,other,&current);
        assert(s.texswitch==uploads && gu.wrap_u==((mode&2)?GU_REPEAT:GU_CLAMP));
    }
    printf("city sampler stage %u: %u batches, signature %08x (expected %08x)\n",
           source_render.h->stage,s.h->n_batch,hash,expected);fflush(stdout);
    assert(hash==expected);
    stage_render_forget(&s);assert(!stage_sampler_owner);
    free(s.object_passes);free(s.batch_bounds);free(s.base);return hash;
}

int main(int argc,char **argv)
{
    static const unsigned expected[]={3794535282u,712745177u,2172855486u,430564677u,0xb3028f87u};
    assert(argc==6);
    for(int i=1;i<argc;i++)check_bank(argv[i],expected[i-1]);
    const char *facade=getenv("JGR_TEST_GRIND_FACADE");
    if(facade)check_bank(facade,0);
    puts("city sampler checks passed: source-matched city decisions and wrap-only bindings");
    return 0;
}
