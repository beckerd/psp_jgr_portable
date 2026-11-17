/* Compare cached pass admission with the original two-pass traversal. */
#include <assert.h>
#define JGR_TEST_GUM_MODEL 1
static void sceKernelDcacheWritebackAll(void){}
#include "stage.c"
#include "render_batch_record.h"
unsigned short test_tunnel[26] __asm__("jgr_ptr_kogane_tunnel_materials_kogane_tunnel_opaque");
static unsigned views,saved,empty,batch_views,batch_before,batch_after,cluts_before,cluts_after;
static uint64_t batch_run(Stage *s,int batched,unsigned view,int reverse,int uv,unsigned *calls,unsigned *cluts)
{
    record_reset();fragment_index_bytes=0;fragment_cache_forget();
    sceGuEnable(GU_BLEND);sceGuEnable(GU_ALPHA_TEST);sceGuDepthMask(GU_TRUE);
    sceGuBlendFunc(GU_ADD,GU_FIX,GU_FIX,0x123,0x456);sceGuAlphaFunc(GU_ALWAYS,7,15);
    sceGuTexOffset(.7f,.8f);test_gu_calls=test_clut_loads=0;
    StageObjectBatch batch;stage_object_batch_begin(&batch,s);
    for(unsigned n=0;n<s->h->n_obj*3;n++) {
        unsigned i=n/3;if(reverse)i=s->h->n_obj-1-i;
        const JgsObj *o=s->obj+i;
        float clip[16]={0},scale=1.f/fmaxf(o->r,1.f);
        clip[0]=clip[5]=clip[10]=scale;clip[15]=1;
        clip[3]=-o->cx*scale;clip[7]=-o->cy*scale;clip[11]=-o->cz*scale;
        if(view==2)clip[11]+=1;
        if(view==3)clip[3]+=20;
        /* Actual caller changes the model transform between placements. */
        sceGumMatrixMode(GU_MODEL);sceGumPushMatrix();sceGumLoadIdentity();
        ScePspFMatrix4 model={0};model.m[0]=model.m[10]=cosf(n*.25f);
        model.m[2]=-sinf(n*.25f);model.m[8]=-model.m[2];model.m[5]=model.m[15]=1;
        model.m[12]=n*3.f;model.m[13]=n%4;model.m[14]=-(float)n;sceGumLoadMatrix(&model);
        if(uv && n%3){
            int tex=(int)(n%s->h->n_tex);float offset=(n%8)*30.f/256.f;
            if(batched)stage_object_batch_draw_uv(&batch,i,view ? clip:NULL,tex,0,offset);
            else stage_draw_obj_uv_clipped(s,i,view ? clip:NULL,tex,0,offset);
        }else if(batched)stage_object_batch_draw(&batch,i,view ? clip:NULL);
        else stage_draw_obj_clipped(s,i,view ? clip:NULL);
        sceGumPopMatrix();
    }
    stage_object_batch_end(&batch);
    *calls=test_gu_calls;*cluts=test_clut_loads;
    /* Final latent state must also match for the following renderer. */
    record_bytes(&gu,sizeof gu);record_bytes(gu_alpha,sizeof gu_alpha);
    record_bytes(gu_uv_offset,sizeof gu_uv_offset);record_bytes(gu_clut_mode,sizeof gu_clut_mode);
    record_bytes(&gu_clut,sizeof gu_clut);record_bytes(&gu_clut_blocks,sizeof gu_clut_blocks);
    return draw_hash;
}
static void check_batch(Stage *s)
{
    for(unsigned view=0;view<4;view++)for(int reverse=0;reverse<2;reverse++)for(int uv=0;uv<2;uv++) {
        unsigned before,after,cb,ca;
        uint64_t a=batch_run(s,0,view,reverse,uv,&before,&cb);
        unsigned triangles=draw_triangles,draws=draw_calls;size_t allocated=gu_used;
        typeof(gu) previous_gu=gu;
        uint64_t b=batch_run(s,1,view,reverse,uv,&after,&ca);
        if(a!=b){fprintf(stderr,"prop batch mismatch sequence=%u view=%u reverse=%d draws=%u/%u triangles=%u/%u\n",batch_views,view,reverse,draws,draw_calls,triangles,draw_triangles);
            for(unsigned k=0;k<sizeof gu;k++)if(((unsigned char *)&gu)[k]!=((unsigned char *)&previous_gu)[k])fprintf(stderr,"GU byte %u: %u/%u\n",k,((unsigned char *)&previous_gu)[k],((unsigned char *)&gu)[k]);abort();}
        assert(draw_triangles==triangles && draw_calls==draws && gu_used==allocated);
        assert(after<=before && ca<=cb);
        batch_views++;batch_before+=before;batch_after+=after;cluts_before+=cb;cluts_after+=ca;
    }
    record_reset();StageObjectBatch batch;stage_object_batch_begin(&batch,s);
    stage_object_batch_draw(&batch,-1,NULL);stage_object_batch_draw(&batch,s->h->n_obj,NULL);
    stage_object_batch_end(&batch);stage_object_batch_end(&batch);
    assert(!test_gu_calls && !draw_calls && !gu_used);
}
static uint64_t run(Stage *s,unsigned object,int cached,const float *clip,int uv,int pass,unsigned *calls)
{
    unsigned char *mask=s->object_passes;if(!cached)s->object_passes=NULL;
    record_reset();
    /* Deliberately different incoming state catches omitted setup/defaults. */
    sceGuEnable(GU_BLEND);sceGuEnable(GU_ALPHA_TEST);sceGuDepthMask(GU_TRUE);
    sceGuBlendFunc(GU_ADD,GU_FIX,GU_FIX,0x123,0x456);sceGuAlphaFunc(GU_ALWAYS,7,15);
    sceGuTexOffset(.7f,.8f);test_gu_calls=0;
    draw_object(s,object,clip,uv,.25f,.5f,pass);
    *calls=test_gu_calls;s->object_passes=mask;
    /* Include latent state, even when the last geometry did not use it. */
    record_bytes(&gu,sizeof gu);record_bytes(gu_alpha,sizeof gu_alpha);
    record_bytes(gu_uv_offset,sizeof gu_uv_offset);record_bytes(gu_clut_mode,sizeof gu_clut_mode);
    record_bytes(&gu_clut,sizeof gu_clut);record_bytes(&gu_clut_blocks,sizeof gu_clut_blocks);
    return draw_hash;
}
static void check(Stage *s)
{
    assert(s->object_passes);
    check_batch(s);
    unsigned char *cached=s->object_passes;s->object_passes=NULL;check_batch(s);s->object_passes=cached;
    for(unsigned i=0;i<s->h->n_obj;i++) {
        const JgsObj *o=s->obj+i;
        if(!o->n_batch) {
            float invalid[16];for(unsigned k=0;k<16;k++)invalid[k]=NAN;
            record_reset();draw_object(s,i,invalid,0,.25f,.5f,-1);
            assert(!test_gu_calls && !gu_used && !draw_calls);empty++;continue;
        }
        for(unsigned view=0;view<4;view++)for(int pass=-1;pass<2;pass++)for(int uv=-1;uv<1;uv++) {
            float clip[16]={0};float scale=1.f/fmaxf(o->r,1.f);
            clip[0]=clip[5]=clip[10]=scale;clip[15]=1;
            clip[3]=-o->cx*scale;clip[7]=-o->cy*scale;clip[11]=-o->cz*scale;
            if(view==2)clip[11]+=1; /* intersect the near plane */
            if(view==3)clip[3]+=20; /* reject the whole model */
            unsigned before,after;
            uint64_t a=run(s,i,0,view?clip:NULL,uv,pass,&before);
            uint64_t b=run(s,i,1,view?clip:NULL,uv,pass,&after);
            if(a!=b){fprintf(stderr,"prop mismatch object=%u view=%u pass=%d uv=%d mask=%u\n",i,view,pass,uv,s->object_passes[i]);abort();}
            assert(after<=before);saved+=before-after;views++;
        }
    }
}
static void load(Stage *s,const char *name)
{
    FILE *f=fopen(name,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    s->base=malloc(n);assert(s->base && fread(s->base,1,n,f)==(size_t)n);fclose(f);
    s->h=(void *)s->base;assert(!memcmp(s->h->magic,"JGS1",4));
    s->tex=(void *)(s->base+s->h->off_tex);s->obj=(void *)(s->base+s->h->off_obj);
    s->batch=(void *)(s->base+s->h->off_batch);s->vert=(void *)(s->base+s->h->off_vert);s->idx=(void *)(s->base+s->h->off_idx);
    assert(!stage_bind_instances(s));stage_prepare_object_passes(s);prepare_batch_bounds(s);
}
int main(int argc,char **argv)
{
    unsigned char pixels[2048]={0};JgsTex tex[60];
    for(unsigned i=0;i<60;i++)tex[i]=(JgsTex){.w=32,.h=32,.off_pix=1024};
    JgsHeader h={.n_tex=60,.n_obj=6,.n_batch=4,.n_vert=3,.n_idx=3};
    JgsVert vert[3]={{.x=-.5f,.y=-.5f,.color=0xff123456},{.x=.5f,.y=-.5f,.color=0xff345678},{.y=.5f,.color=0xff987654}};
    unsigned short idx[3]={0,1,2};
    JgsBatch batches[4]={{.n_vert=3,.n_idx=3},{.n_vert=3,.n_idx=3,.flags=JGS_B_ALPHA},
        {.n_vert=3,.n_idx=0,.flags=JGS_B_NOTEX},{.n_vert=3,.n_idx=3,.tex=59,.flags=JGS_B_ALPHA}};
    JgsObj obj[6]={{.r=1,.n_batch=1},{.r=1,.first_batch=1,.n_batch=1},
        {.r=1,.n_batch=3},{.r=1,.first_batch=2,.n_batch=1},{.r=1,.first_batch=3,.n_batch=1},{0}};
    Stage s={.base=pixels,.h=&h,.tex=tex,.obj=obj,.batch=batches,.vert=vert,.idx=idx};
    stage_prepare_object_passes(&s);prepare_batch_bounds(&s);check(&s);
    /* Sampler changes between mipmapped/untextured/ordinary strips survive
       shared bindings, including repeated use of the same texture. */
    stage_mips.owner=&s;stage_mips.slot[0]=1;
    stage_mips.pixels[0][0]=pixels;stage_mips.pixels[0][1]=pixels+512;check(&s);
    memset(&stage_mips,0,sizeof stage_mips);
    /* The cache precedes JRS binding: tex59 can switch from alpha to opaque. */
    StageRenderHeader header={.stage=2,.key=KOGANE_TUNNEL_STAGE_KEY};
    memset(test_tunnel,0xff,sizeof test_tunnel);test_tunnel[0]=3;
    source_render.owner=&s;source_render.h=&header;check(&s);memset(&source_render,0,sizeof source_render);
    free(s.object_passes);free(s.batch_bounds);
    for(int i=1;i<argc;i++) {
        s=(Stage){0};load(&s,argv[i]);check(&s);
        free(s.object_passes);free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    }
    assert(saved && empty);
    printf("prop views=%u empty_models=%u skipped_GU_calls=%u equivalent=1\n",views,empty,saved);
    assert(batch_after<batch_before && cluts_after<cluts_before);
    printf("prop batching sequences=%u GU=%u->%u palettes=%u->%u order_geometry_state_equivalent=1\n",
        batch_views,batch_before,batch_after,cluts_before,cluts_after);
    puts("prop pass checks passed");return 0;
}
