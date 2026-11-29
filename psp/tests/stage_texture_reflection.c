#define main prop_fixture_main
#include "prop_passes.c"
#undef main
StagePedProxyBank fixture_banks[2] __asm__("jgr_data_stage_ped_proxy_data_stage_ped_proxy_banks");
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

/* A single-tile mirror can be folded entirely into the stored UVs.
   Crossing a seam must retain one ordinary repeat of the source page. */
static void check_uv_plan(void)
{
    JgsVert vertices[3]={0};
    JgsBatch batch={.n_vert=3,.n_idx=3};
    Stage stage={.vert=vertices};
    GrindCityBatchAddress mirror={.source_wraps=1u<<12,.uv_divisors=1};
    const float factor=255.f/256.f;
    const struct {float u[2],v[2],scale[2],offset[2];unsigned mode;} cases[]={
        {{-1.75f,-.75f},{1.25f,1.75f},{1,-1},{0,2},1},  /* U repeats, V folds. */
        {{-1.75f,-1.25f},{.25f,1.25f},{1,1},{2,0},2},  /* U folds, V repeats. */
        {{-.75f,.25f},{-1.5f,.5f},{1,1},{0,0},0},      /* Both repeat. */
        {{-.75f,-.25f},{.25f,.75f},{-1,1},{0,0},3}     /* Both fold. */
    };
    for(unsigned i=0;i<sizeof cases/sizeof cases[0];i++){
        vertices[0].u=vertices[2].u=cases[i].u[0]/factor;
        vertices[1].u=cases[i].u[1]/factor;
        vertices[0].v=vertices[1].v=cases[i].v[0]/factor;
        vertices[2].v=cases[i].v[1]/factor;
        StageUvPlan plan=stage_uv_plan(&stage,&batch,&mirror);
        assert(plan.mode==cases[i].mode);
        for(unsigned axis=0;axis<2;axis++){
            assert(plan.scale[axis]==cases[i].scale[axis]*factor);
            assert(plan.offset[axis]==cases[i].offset[axis]);
        }
    }
}

static void check_city_images(Stage *s)
{
    unsigned ordinary=0,grid=0,wall=0;
    for(unsigned i=0;i<s->h->n_batch;i++){
        const JgsBatch *b=s->batch+i;
        if(!b->n_idx || (b->flags&JGS_B_NOTEX))continue;
        unsigned mode=stage_sampler_mode(s,b);
        assert(mode<=3);
        const JgsTex *t=s->tex+b->tex;
        const void *pixels=texture_owner==s && b->tex<STAGE_TEXTURE_CACHE_SLOTS && texture_pixels[b->tex]
            ? texture_pixels[b->tex]:texture_address(s,t,t->off_pix);
        int current=-1;
        stage_bind_material(s,stage_sampler_key(s,b),&current);
        assert(gu.texture==pixels && gu.texwidth==t->w && gu.texheight==t->h);
        assert(gu.wrap_u==((mode&2) ? GU_CLAMP:GU_REPEAT));
        assert(gu.wrap_v==((mode&1) ? GU_CLAMP:GU_REPEAT));
        if(b->tex==130 || b->tex==131){
            assert(mode==(b->tex==130 ? 1u:2u));
            grid++;
        }else ordinary++;
        if(stage_grind_wall_split(s,b))wall++;
    }
    assert(ordinary && grid && wall==5);
    printf("Grind Square source images: %u city batches, %u window atlas batches, %u split wall batches\n",
           ordinary,grid,wall);
}

static void check_city_visibility(const char *game)
{
    assert(chdir(game)==0);
    Stage s={0};
    void *vram=memalign(64,704512);
    assert(vram && !stage_load_city_vram(&s,"data/assets/stage6.jgs",vram,704512));
    assert(s.grind_address && s.grind_address->source_geometry_key!=s.grind_address->adjusted_geometry_key);
    assert(!stage_render_load(&s,"data/assets/stage6.jrs"));
    check_city_images(&s);
    const char *visibility="data/assets/stage6.jvo";
    assert(!stage_visibility_load(&s,visibility) && stage_window_planes);

    JgsVert *v=(JgsVert *)stage_batch_vertices(&s,s.batch);
    unsigned original=v->color;
    v->color^=1;
    assert(stage_visibility_load(&s,visibility)==-3 && !visibility_owner);
    v->color=original;
    assert(!stage_visibility_load(&s,visibility) && stage_window_planes);
    assert(stage_apply_sign_offsets(&s)>0);
    stage_free(&s);free(vram);
}

int main(int argc,char **argv)
{
    check_uv_plan();
    if(argc==2)check_city_visibility(argv[1]);
    puts("signed UV folds and source-page repeat checks passed");
    return 0;
}
