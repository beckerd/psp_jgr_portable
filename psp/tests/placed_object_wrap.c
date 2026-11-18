/* Check the live sampler and UV animation on each submitted object batch. */
static void check_sampler(void);
#define JGR_TEST_DRAW_OBSERVER(primitive,format,count,indices,vertices) check_sampler()
#define main prop_reference_main
#include "prop_passes.c"
#undef main

static const void *scroll_pixels;
static float scroll_v;
static unsigned checked,scroll_draws,additive_draws;
static int luminous_object;

static void check_sampler(void)
{
    if(!gu.enabled[GU_TEXTURE_2D]) {
        if(luminous_object && gu.dst==GU_FIX) {
            assert(gu.enabled[GU_BLEND] && gu.op==GU_ADD && gu.src==GU_SRC_ALPHA && gu.df==0xffffff);
            additive_draws++;
        }else if(gu.enabled[GU_BLEND])assert(gu.dst==GU_ONE_MINUS_SRC_ALPHA);
        return;
    }
    if(gu.enabled[GU_BLEND])assert(gu.dst==GU_ONE_MINUS_SRC_ALPHA);
    int scrolling=scroll_pixels && gu.texture==scroll_pixels;
    assert(gu.wrap_v==GU_CLAMP && gu.wrap_u==(scrolling ? GU_REPEAT:GU_CLAMP));
    assert(gu_uv_offset[0]==0.f && gu_uv_offset[1]==(scrolling ? scroll_v:0.f));
    checked++;scroll_draws+=scrolling;
}

int main(int argc,char **argv)
{
    assert(argc==7);
    for(int file=1;file<argc;file++) {
        Stage s={0};load(&s,argv[file]);int tex=file==6 ? 1:-1;
        scroll_pixels=tex>=0 ? s.base+s.tex[tex].off_pix:NULL;
        unsigned count=checked;
        for(unsigned batched=0;batched<2;batched++) {
            record_reset();StageObjectBatch group;stage_object_batch_begin(&group,&s);
            scroll_v=batched ? 210.f/256.f:30.f/256.f;
            for(unsigned i=0;i<s.h->n_obj;i++) {
                luminous_object=(file==3 && (i==1 || i==14)) || (file==5 && (i==16 || i==33));
                const JgsObj *obj=s.obj+i;float scale=1.f/fmaxf(obj->r,1.f);
                float clip[16]={0};clip[0]=clip[5]=clip[10]=scale;clip[15]=1.f;
                clip[3]=-obj->cx*scale;clip[7]=-obj->cy*scale;clip[11]=-obj->cz*scale;
                stage_draw_placed_object(&s,batched ? &group:NULL,i,batched ? clip:NULL,tex,scroll_v);
            }
            stage_object_batch_end(&group);
            assert(gu_uv_offset[0]==0.f && gu_uv_offset[1]==0.f);
        }
        if(tex>=0) {
            /* Keep the same image bound while its placement switches
               between animated and stationary use. */
            unsigned object=0;
            while(object<s.h->n_obj && (s.obj[object].n_batch!=1 ||
                  s.batch[s.obj[object].first_batch].tex!=tex))object++;
            assert(object<s.h->n_obj);
            StageObjectBatch group;stage_object_batch_begin(&group,&s);
            for(unsigned frame=0;frame<3;frame++) {
                int selected=frame==1 ? -1:tex;
                scroll_pixels=selected<0 ? NULL:s.base+s.tex[tex].off_pix;
                stage_draw_placed_object(&s,&group,(int)object,NULL,selected,scroll_v);
            }
            stage_object_batch_end(&group);
        }
        assert(checked>count);
        free(s.object_passes);free(s.batch_bounds);free(s.base);
    }
    assert(scroll_draws && additive_draws==8);
    printf("placed-object wrap checks passed: %u textured draws, %u scrolling strips\n",checked,scroll_draws);
    return 0;
}
