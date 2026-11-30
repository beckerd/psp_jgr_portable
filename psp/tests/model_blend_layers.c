/* Compare the emitted PSP state against original opaque and glow strips. */
static void observe_layer(int count);
#define JGR_TEST_DRAW_OBSERVER(p,f,n,i,v) observe_layer(n)
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main

static unsigned opaque,glow,alpha;
static void observe_layer(int count)
{
    if(!gu.enabled[GU_BLEND]) {
        assert(!gu.depthmask);
        opaque+=count/3;
    } else {
        assert(gu.depthmask && !gu.enabled[GU_ALPHA_TEST] && gu.src==GU_SRC_ALPHA);
        if(gu.dst==GU_FIX){assert(gu.df==0xffffff);glow+=count/3;}
        else {assert(gu.dst==GU_ONE_MINUS_SRC_ALPHA);alpha+=count/3;}
    }
}

static void check_layers(const char *path,int model,int train,unsigned expected_glow,int roster)
{
    Chars bank={0};
    assert(!(roster ? chars_load_roster(&bank,path,1ULL<<model):chars_load(&bank,path)));
    record_reset();chars_frame_begin();float root[16];m_ident(root);opaque=glow=alpha=0;
    if(train) {
        for(int pass=0;pass<2;pass++)chars_draw_material_pass(&bank,0,root,NULL,-1,0,1,NULL,pass);
        assert(opaque==128 && alpha==624);
    } else {
        chars_draw_one_xf(&bank,model,root,0,0);
        assert(!gu.enabled[GU_BLEND] && !gu.depthmask && !alpha);
        if(model==34)assert(opaque>glow);
        else assert(!opaque);
    }
    assert(glow==expected_glow);
    chars_frame_end();chars_free(&bank);
}
static void check_movie_beacon(const char *path)
{
    Chars bank={0};
    assert(!chars_load(&bank,path));
    float root[16],guard[6][4]={{0}};m_ident(root);
    for(int visible=0;visible<2;visible++) {
        for(unsigned i=0;i<6;i++)guard[i][3]=visible ? 1.f:-1.f;
        record_reset();chars_frame_begin();opaque=glow=alpha=0;
        /* Movie 28, shot 3, car body and rotating police light. */
        chars_draw_movie_actor(&bank,134,root,NULL,guard);
        assert(opaque==4158 && glow==(visible ? 72u:0u) && !alpha);
        assert(!gu.enabled[GU_BLEND] && !gu.depthmask);
        chars_frame_end();
    }
    chars_free(&bank);
}
int main(int argc,char **argv)
{
    assert(argc==6);
    check_layers(argv[1],0,0,160,0);
    check_layers(argv[2],34,0,8,0);
    check_layers(argv[3],34,0,8,1);
    check_layers(argv[4],0,1,8,0);
    check_movie_beacon(argv[5]);
    puts("Model glow, alpha and opaque draw-state checks passed");
    return 0;
}
