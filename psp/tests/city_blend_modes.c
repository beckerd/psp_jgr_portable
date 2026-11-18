/* Verify the city source-material exceptions through actual direct GU draws. */
static void observe_city_blend(const void *vertices);
#define JGR_TEST_DRAW_OBSERVER(primitive,format,count,indices,vertices) observe_city_blend(vertices)
#define main prop_reference_main
#include "prop_passes.c"
#undef main
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
float test_volume[36] __asm__("jgr_data_mixed_stage_render_inc__volume_0_volume");
unsigned test_seeds[3] __asm__("jgr_data_mixed_stage_render_inc__seeds_0_seeds");

static Stage *city;
static unsigned object_index,stage_id,additive,destination_alpha;

static void observe_city_blend(const void *vertices)
{
    const JgsObj *obj=city->obj+object_index;
    for(unsigned i=obj->first_batch;i<obj->first_batch+obj->n_batch;i++) {
        const JgsBatch *b=city->batch+i;
        if(stage_batch_vertices(city,b)!=vertices)continue;
        int expected=GU_ONE_MINUS_SRC_ALPHA;
        if(stage_id==1 && i==1167)expected=GU_FIX;
        if(stage_id==3) {
            if(i==1112 || i==1120 || i==1126 || (i>=1292 && i<=1314 && !(i&1)) ||
               (i>=1865 && i<=1883 && (i&1)) || i==2265)expected=GU_FIX;
            if(i==1819 || (i>=2134 && i<=2139) || i==2785)expected=GU_DST_ALPHA;
        }
        if(expected!=GU_ONE_MINUS_SRC_ALPHA || gu.enabled[GU_BLEND]) {
            assert(gu.enabled[GU_BLEND] && gu.src==GU_SRC_ALPHA && gu.dst==expected);
            if(expected==GU_FIX){assert(gu.df==0xffffff);additive+=b->n_idx/3;}
            if(expected==GU_DST_ALPHA)destination_alpha+=b->n_idx/3;
        }
        return;
    }
    assert(0 && "draw vertices do not belong to city object");
}

int main(int argc,char **argv)
{
    assert(argc==5);
    for(int i=1;i<argc;i+=2) {
        Stage s={0};load(&s,argv[i]);assert(!stage_render_load(&s,argv[i+1]));
        city=&s;stage_id=source_render.h->stage;
        for(object_index=0;object_index<s.h->n_obj;object_index++) {
            record_reset();stage_draw_obj(&s,object_index);assert(!gu.enabled[GU_BLEND]);
        }
        stage_render_forget(&s);free(s.object_passes);free(s.prop_draw_cache);
        free(s.batch_bounds);free(s.base);
    }
    assert(additive==132 && destination_alpha==30);
    puts("city blend checks passed: additive and destination-alpha strips and surrounding draws");
}
