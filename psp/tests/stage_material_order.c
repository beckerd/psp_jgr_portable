#define CITY_MESH_TEST_NO_MAIN 1
#define STAGE_COMMAND_TEST_CAPTURE 1
#include "stage_screen_cached.c"
static void palette_synthetic(void)
{
    /* The 8x4 and 4x2 indexed mip levels each occupy a 128-byte GE tile. */
    unsigned char pixels[128]={0},lower[2*128]={0};
    JgsHeader h={.n_tex=1};JgsTex t={.w=16,.h=8};Stage s={.base=pixels,.h=&h,.tex=&t};
    pixels[90]=7;stage_palette_mode(1);stage_palette_frame_begin();stage_palette_prepare(&s);
    assert(stage_palette_count(&s,0)==1);
    pixels[90]=8;stage_palette_prepare(&s);assert(stage_palette_count(&s,0)==2);
    lower[128+3]=255;stage_mips.owner=&s;stage_mips.slot[0]=1;
    stage_mips.levels[0]=2;stage_mips.lower[0]=lower;
    stage_mipmaps_enabled=0;stage_palette_prepare(&s);assert(stage_palette_count(&s,0)==32);
    stage_mipmaps_enabled=1;memset(&stage_mips,0,sizeof stage_mips);
    water_surface.owner=&s;assert(stage_palette_count(&s,60)==4);water_surface.owner=NULL;
    stage_palette_mode(0);assert(stage_palette_count(&s,60)==32); /* unknown texture */
    stage_palette_frame_begin();assert(stage_palette_count(&s,0)==32);
    palette_owner=NULL;
}
static void palette_coverage(const Stage *s)
{
    for(unsigned i=0;i<s->h->n_tex;i++) {
        unsigned limit=stage_palette_count(s,i)*8;
        if(stage_water_texture(s,i)) {
            for(unsigned j=1088;j<66624;j++)assert(water_surface.data[j]<limit);
        } else {
            const JgsTex *t=s->tex+i;const unsigned char *pixels=texture_address(s,t,t->off_pix);
            for(unsigned j=0;j<(unsigned)t->w*t->h;j++)assert(pixels[j]<limit);
            unsigned slot=stage_mips.owner==s ? stage_mips.slot[i]:0;
            if(slot)for(unsigned j=0;j<((unsigned)t->w*t->h)*5/16;j++)
                assert(stage_mips.lower[slot-1][j]<limit);
        }
    }
}
int main(int argc,char **argv)
{
    palette_synthetic();assert(argc>1);char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    capture_unordered=1;
    for(unsigned cached=0;cached<2;cached++)for(unsigned planned=0;planned<2;planned++)for(int a=1;a<argc;a++) {
        command_cache_enabled=cached ? 2:0;stage_city_plan_mode(planned);capture_visible_only=planned;
        Stage s={0};load(&s,argv[a]);prepare_clip_groups(&s);
        char side[1024];strcpy(side,argv[a]);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
        strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));
        stage_apply_sign_offsets(&s);assert(!citysky_bind_stage(&s,source_render.h->stage));
        unsigned mesh[6];stage_reduce_city_mesh(&s,mesh);
        stage_palette_prepare(&s);
        unsigned long long binds[3]={0},draws[3]={0},palette_bytes[3]={0};
        for(unsigned i=0;i<32;i++) {
            uint64_t reference=0;unsigned triangles=0;
            for(unsigned mode=0;mode<3;mode++) {
                stage_material_order_mode(mode==2);stage_palette_mode(mode!=0);
                unsigned before[2],after[2];stage_palette_totals(before);capture_variant=mode;capture_view=i;
                rendered(&s,(float[3]){883.364014f,67.85672f,-948.578247f},.19f+i*.19634954f,-.09f,38);
                stage_palette_totals(after);palette_bytes[mode]+=after[1]-before[1];
                palette_coverage(&s);binds[mode]+=s.texswitch;draws[mode]+=draw_calls;
                if(!mode){reference=capture_hash;triangles=capture_triangles;}
                else if(capture_hash!=reference || triangles!=capture_triangles) {
                    fprintf(stderr,"material geometry mismatch stage=%u view=%u triangles=%u/%u\n",source_render.h->stage,i,triangles,capture_triangles);abort();
                }
            }
        }
        printf("material cached=%u planned=%u stage=%u texture_binds=%llu/%llu/%llu draws=%llu/%llu/%llu palette_bytes=%llu/%llu/%llu\n",cached,planned,source_render.h->stage,binds[0],binds[1],binds[2],draws[0],draws[1],draws[2],palette_bytes[0],palette_bytes[1],palette_bytes[2]);
        /* Moving views intentionally let plans warm between calls. They
           may skip more wholly off-screen batches; visible hashes above
           must still match. Without plans, palette trimming changes no binds. */
        if(!planned)assert(binds[1]==binds[0]);
        assert(binds[2]<=binds[0]);
        assert(palette_bytes[2]<=palette_bytes[1] && palette_bytes[1]<palette_bytes[0]);
        stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
        free(s.clip_groups);free(s.object_passes);if(!s.batch_bounds_borrowed)free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    }
    puts("city material checks passed");
}
