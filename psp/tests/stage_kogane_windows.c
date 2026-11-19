/* Exercise the exterior, interior and painted facade using the shipped JRS. */
#define main prop_fixture_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

static void check_selection(Stage *s,int exterior,int interior)
{
    /* An orthographic box encloses the factory in both LODs. Check the
       objects surviving the actual stage preparation as well as source LOD. */
    float clip[16]={0},planes[6][4],guard[6][4];
    clip[0]=clip[5]=clip[10]=.002f;clip[15]=1.f;
    clip[3]=295.f*.002f;clip[7]=-251.f*.002f;clip[11]=-528.f*.002f;
    clip_planes(clip,planes,guard);stage_prepare_draw(s,planes,clip,0);
    assert(source_render.choice[100]==exterior && source_render.choice[101]==interior);
    assert((stage_prepared.objects[109]>=0)==(exterior==1));
    assert((stage_prepared.objects[1151]>=0)==(exterior==2));
    assert((stage_prepared.batches[3053]>=0)==(exterior==2));
    assert((stage_prepared.objects[110]>=0)==(interior==1));
}

int main(int argc,char **argv)
{
    assert(argc==3);Stage s={0},unloaded={0};
    stage_kogane_window_openings(&unloaded,1);
    load(&s,argv[1]);assert(!stage_render_load(&s,argv[2]));
    const unsigned count=source_render.h->records;
    size_t size=count*sizeof(StageRenderRecord);
    StageRenderRecord *original=malloc(size);unsigned char *choices=malloc(count);
    assert(original && choices);memcpy(original,source_render.record,size);
    assert(original[100].source==0x8cd6b2b0u && original[101].source==0x8cd6b320u);
    assert(original[100].lod2==90000.f && original[101].lod2==90000.f);
    StageRenderHeader *header=(void *)source_render.data;
    header->key^=1u;stage_kogane_window_openings(&s,1);header->key^=1u;
    assert(!memcmp(original,source_render.record,size));
    StageRenderRecord *shell=(StageRenderRecord *)source_render.record+100;
    for(unsigned i=0;i<2;i++) {
        shell[i].source^=1u;stage_kogane_window_openings(&s,1);shell[i].source^=1u;
        assert(!memcmp(original,source_render.record,size));
    }
    stage_set_source_rendering(1,1,1);stage_render_sector(&s,89);
    const float distances[]={299,300,301,299};
    for(unsigned i=0;i<sizeof distances/sizeof *distances;i++) {
        const float *p=original[100].position;
        float eye[3]={p[0],p[1],p[2]+distances[i]},forward[3]={0,0,-1};
        int lod=distances[i]>=300 ? 2:1;
        stage_render_view(&s,eye,forward,1.5f,NULL);
        check_selection(&s,lod,lod);memcpy(choices,source_render.choice,count);
        stage_kogane_window_openings(&unloaded,1);
        assert(stage_prepared.ready && !memcmp(original,source_render.record,size));
        stage_kogane_window_openings(&s,1);
        assert(!stage_prepared.ready);
        for(unsigned j=0;j<count;j++) {
            StageRenderRecord expected=original[j];
            if(j==100 || j==101)expected.lod2=0;
            assert(!memcmp(&expected,source_render.record+j,sizeof expected));
        }
        check_selection(&s,1,1);
        for(unsigned j=0;j<count;j++)if(j!=100 && j!=101)assert(choices[j]==source_render.choice[j]);
        stage_kogane_window_openings(&s,1);assert(stage_prepared.ready);
        stage_kogane_window_openings(&s,0);assert(!stage_prepared.ready);
        check_selection(&s,lod,lod);
        assert(!memcmp(choices,source_render.choice,count) && !memcmp(original,source_render.record,size));
        stage_kogane_window_openings(&s,0);assert(stage_prepared.ready);
    }
    /* The house simulation and the camera may occupy different sectors. */
    stage_kogane_window_openings(&s,1);
    stage_render_sector(&s,0);check_selection(&s,1,0);
    stage_render_sector(&s,1);check_selection(&s,0,0);
    stage_render_sector(&s,89);
    stage_render_view(&s,(float[3]){5000,280,5000},(float[3]){0,0,-1},1.5f,NULL);
    check_selection(&s,0,0);
    /* Reload at the same Stage address while the override is active. */
    assert(!stage_render_load(&s,argv[2]));
    assert(!memcmp(original,source_render.record,size));stage_free(&s);
    stage_kogane_window_openings(&s,1);free(choices);free(original);
    puts("Kogane window handoff checks passed");
}
