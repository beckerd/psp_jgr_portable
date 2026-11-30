/* Exercise the actual pickup loop extracted from main.c by the test runner. */
#include <assert.h>
#define CHAR_GE_SKINNING 1
#define JGR_TEST_GUM_MODEL 1
#ifndef chars_sample_span
#define PICKUP_TEST_COUNT_SAMPLES 1
#include "pose_sample.h"
static unsigned pickup_test_samples;
static void pickup_count_sample(CharSampleSpan *span,unsigned bone,CharPose *pose)
{pickup_test_samples++;chars_sample_span(span,bone,pose);}
static void pickup_count_prepared(const CharSampleCursor *sample,unsigned bone,CharPose *pose)
{pickup_test_samples++;chars_sample_prepared(sample,bone,pose);}
#define chars_sample_span pickup_count_sample
#define chars_sample_prepared pickup_count_prepared
#endif
static void sceKernelDcacheWritebackAll(void){}
#if !JGR_TEST_PROP_ME
static void sceKernelDcacheWritebackRange(const void *p,unsigned bytes){(void)p;(void)bytes;}
#endif
#include "charanim.c"
#include "charanim_scope.h"
#include "graffiti.h"
#include "object_view.h"
#include "render_batch_record.h"
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
/* The zero-angle flight fixture isolates batching from source TRS math. */
void player_scene_matrix(const float p[3],const int32_t a[3],const float s[3],float out[16])
{assert(!a[0] && !a[1] && !a[2]);m_ident(out);for(unsigned k=0;k<3;k++){out[k*5]=s[k];out[k*4+3]=p[k];}}
#include "pickup_loop.inc"
typedef struct {
    JgcHeader h;JgcChar model[4];JgcBone bone[4];JgcBatch batch[4];
    SkinVert vertices[12];unsigned short indices[12];JgcTex texture;unsigned char pixels[2048];
} Fixture;
static void synthetic(Chars *c,Fixture *f)
{
    *f=(Fixture){.h={.magic="JGC2",.n_chars=4,.n_bones=4,.n_batches=4,.n_verts=12,.n_idx=12,.n_tex=1},
        .texture={.w=32,.h=32,.off_pix=1024}};
    for(unsigned i=0;i<4;i++) {
        f->model[i]=(JgcChar){.bone0=i,.nbones=1};
        f->bone[i]=(JgcBone){.parent=-1,.scl={1,1,1},.batch0=i,.nbatch=1};
        f->batch[i]=(JgcBatch){.vert_off=i*3,.idx_off=i*3,.n_vert=3,.n_idx=3};
        for(unsigned k=0;k<3;k++) {
            f->vertices[i*3+k]=(SkinVert){.color=0xff987654u+k,.x=k==1?1:0,.y=k==2?1:0};
            f->indices[i*3+k]=k;
        }
    }
    *c=(Chars){.base=f->pixels,.h=&f->h,.chars=f->model,.bones=f->bone,.batch=f->batch,
        .verts=f->vertices,.idx=f->indices,.tex=&f->texture,.vert_stride=28};
}
static void load(Chars *c,const char *name)
{
    FILE *f=fopen(name,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    c->base=malloc(n);assert(c->base && fread(c->base,1,n,f)==(size_t)n);fclose(f);
    c->h=(void *)c->base;JgcHeader *h=c->h;
    assert(!memcmp(h->magic,"JGC2",4) || !memcmp(h->magic,"JGC3",4));
    c->chars=(void *)(c->base+h->off_chars);c->bones=(void *)(c->base+h->off_bones);c->batch=(void *)(c->base+h->off_batches);
    c->verts=c->base+h->off_verts;c->idx=(void *)(c->base+h->off_idx);c->tex=(void *)(c->base+h->off_tex);
    c->motions=(void *)(c->base+h->off_motions);c->vert_stride=h->magic[3]=='3'?40:28;
}
static uint64_t run(Chars *c,Chars *health,int scoped,int mixed,float opacity,unsigned *calls,unsigned *palettes,unsigned tick)
{
    Can cans[16];CanDrop drops[4]={{0}};
    for(unsigned i=0;i<16;i++)cans[i]=(Can){.x=i*4,.z=i%2 ? 100:20,.kind=i%4/2,.active=1,.scale=1,.frame=17};
    Graffiti g={.cans=cans,.ncans=16};
    if(mixed) {
        cans[3].kind=2;cans[7].kind=3;cans[5].taken=1;cans[10].active=0;
        cans[11].x=2000;cans[12].scale=0;cans[15].kind=2;
        for(unsigned i=0;i<4;i++) {
            drops[i].can=(Can){.x=20,.z=40,.kind=i,.active=1,.scale=1,.frame=17};
            drops[i].flight.state=i==3?3:1;drops[i].flight.pos[0]=10;drops[i].flight.pos[2]=50;
            if(i<3)drops[i].next=drops+i+1;
        }
        g.can_drops=drops;
    }
    for(unsigned i=0;i<16;i++) {
        cans[i].x+=sinf(tick*.13f)*30;cans[i].y=cosf(tick*.2f)*5;
        cans[i].frame=tick+17.f+(tick%3==1 ? (i%4)*.25f:0);
        if(cans[i].scale)cans[i].scale=.1f+(tick%10)*.1f;
    }
    for(unsigned i=0;i<4;i++) {
        drops[i].flight.pos[0]+=sinf(tick*.08f)*40;
        drops[i].flight.pos[1]+=cosf(tick*.1f)*10;
    }
    const float eye[3]={sinf(tick*.1f)*50,0,cosf(tick*.1f)*40};
    const float planes[6][4]={{1,0,0,500},{-1,0,0,500},{0,1,0,500},{0,-1,0,500},{0,0,1,500},{0,0,-1,500}};
    ObjectView objects;test_small[0][0]=110;test_small[0][1]=120;test_small[0][2]=26;test_small[0][3]=240;
    const float forward[3]={sinf(tick*.031f),0,cosf(tick*.031f)};
    object_view_setup(&objects,1,eye,forward,1,1);
    record_reset();chars_frame_begin();chars_fade_begin(opacity);
    const ObjectView *view=tick%2 ? &objects:NULL;
    if(scoped)cans_draw(&g,c,health,eye,planes,view);else cans_draw_reference(&g,c,health,eye,planes,view);
    assert(!actor_scope_bank && !actor_scope_open);
    *calls=test_gu_calls;*palettes=test_clut_loads;
    /* A subsequent ordinary actor must not inherit the pickup bank's cache. */
    float root[16];m_ident(root);chars_draw_one_xf(health,0,root,0,17);
    chars_fade_end();chars_frame_end();return draw_hash;
}
static void check(Chars *c,Chars *health)
{
    for(unsigned mixed=0;mixed<2;mixed++)for(unsigned faded=0;faded<2;faded++) {
        unsigned before,pb,after,pa;float opacity=faded?.4f:1;
        uint64_t a=run(c,health,0,mixed,opacity,&before,&pb,0),b=run(c,health,1,mixed,opacity,&after,&pa,0);
        assert(a==b && after<before && pa<=pb);
        printf("pickup mixed=%u faded=%u GU=%u->%u palettes=%u->%u equivalent=1\n",mixed,faded,before,after,pb,pa);
    }
    unsigned original=0,optimized=0;
    for(unsigned tick=1;tick<120;tick++) {
        unsigned before,pb,after,pa;
#ifdef PICKUP_TEST_COUNT_SAMPLES
        pickup_test_samples=0;
#endif
        uint64_t a=run(c,health,0,1,.4f,&before,&pb,tick);
#ifdef PICKUP_TEST_COUNT_SAMPLES
        original+=pickup_test_samples;pickup_test_samples=0;
#endif
        uint64_t b=run(c,health,1,1,.4f,&after,&pa,tick);
#ifdef PICKUP_TEST_COUNT_SAMPLES
        optimized+=pickup_test_samples;
#endif
        assert(a==b && after<=before && pa<=pb);
    }
#ifdef PICKUP_TEST_COUNT_SAMPLES
    assert(optimized<original);
    printf("pickups moving: 119 views, exact geometry/state; samples=%u->%u\n",original,optimized);
#endif
    forget_preparation(c);forget_preparation(health);
    for(unsigned i=0;i<PICKUP_LOCAL_SLOTS;i++)assert(pickup_locals[i].bank!=c && pickup_locals[i].bank!=health);
    Graffiti empty={0};const float eye[3]={0},planes[6][4]={{0}};
    record_reset();cans_draw(&empty,c,health,eye,planes,NULL);
    assert(!test_gu_calls && !actor_scope_bank && !actor_scope_open);
}
static void root_checks(Chars *c)
{
    /* Spinning/mirrored drops and staggered animation keys. Reuse the same
       keys with different roots; exercise cache eviction and CPU fallback. */
    for(unsigned tick=0;tick<96;tick++) {
        uint64_t expected=0;unsigned before=0;
        for(unsigned optimized=0;optimized<2;optimized++) {
            record_reset();chars_frame_begin();chars_fade_begin(tick%2 ? .35f:1);
            if(optimized)chars_pickups_begin();
            for(unsigned i=0;i<20;i++) {
                float root[16],pos[3]={i*8-40.f,sinf(tick*.17f)*10,20+tick*.5f};
                float scale[3]={i%2 ? -.8f:1,.7f+(i%4)*.1f,1.2f};
                int ang[3]={tick*71+i*213,tick*411+i*43,tick*31+i*373};
                chars_local_matrix(root,0,pos,ang,scale);
                int ci=i%c->h->n_chars,rest=i%5==0;float frame=tick+((i%7)*.25f);
                if(optimized)chars_draw_pickup(c,ci,root,frame,rest);
                else if(rest)chars_draw_one_rest(c,ci,root);
                else chars_draw_one_xf(c,ci,root,0,frame);
            }
            if(optimized)chars_pickups_end();
            chars_fade_end();chars_frame_end();
            if(!optimized){expected=draw_hash;before=test_gu_calls;}
            else assert(draw_hash==expected && test_gu_calls<=before);
        }
    }
    /* A released/reloaded bank at the same address must never retain locals. */
    forget_preparation(c);
    for(unsigned i=0;i<PICKUP_LOCAL_SLOTS;i++)assert(pickup_locals[i].bank!=c);
    puts("pickups: 96 spinning/scaled/mirrored root sets, staggered/wrapped phases, exact geometry/state");
}
static void soul_checks(Chars *c)
{
    /* First three are on screen (one on the edge). The others are past a
       side plane, outside the source task view, or already inactive. */
    GraffitiSoul rows[]={
        {.active=1,.position={2,1,20}}, {.active=1,.position={-3,-2,40}},
        {.active=1,.position={-51,1,60}}, {.active=1,.position={-60,1,62}},
        {.active=1,.position={2,1,260}}, {.position={2,1,25}}
    };
    Graffiti g={.souls=rows,.nsouls=sizeof rows/sizeof *rows};
    const float planes[6][4]={{1,0,0,50},{-1,0,0,50},{0,1,0,50},
                               {0,-1,0,50},{0,0,1,100},{0,0,-1,400}};
    ObjectView view;const float eye[3]={0},forward[3]={0,0,1};
    object_view_setup(&view,1,eye,forward,1,1);
    chars_prepare_soul(c);
    assert(soul_mesh.batch && soul_mesh.radius>=5.9f && soul_mesh.radius<6.3f);
    unsigned before=0,after=0,samples=0;
    for(unsigned f=0;f<29;f++) {
        for(unsigned i=0;i<g.nsouls;i++)rows[i].frame=(f+7*i)%29;
        uint64_t reference=0;
        for(int fast=0;fast<=1;fast++) {
            record_reset();chars_frame_begin();
#ifdef PICKUP_TEST_COUNT_SAMPLES
            pickup_test_samples=0;
#endif
            if(fast)chars_draw_souls(c,&g,planes,&view);
            else for(unsigned i=0;i<3;i++) {
                const float *p=rows[i].position;float root[16];m_ident(root);
                root[3]=p[0];root[7]=p[1];root[11]=p[2];
                chars_draw_effect(c,2,root,rows[i].frame,1.f);
            }
            assert(draw_calls==3 && draw_triangles==6);
            if(fast)after+=test_gu_calls;else before+=test_gu_calls;
#ifdef PICKUP_TEST_COUNT_SAMPLES
            if(fast)assert(pickup_test_samples==0);else samples+=pickup_test_samples;
#endif
            /* Opaque health draws see the same restored GE state. */
            float root[16];m_ident(root);chars_draw_one_xf(c,0,root,0,0);
            if(!fast)reference=draw_hash;else assert(reference==draw_hash);
            chars_frame_end();
        }
    }
    assert(after<before);
    for(unsigned i=0;i<3;i++)rows[i].active=0;
    record_reset();chars_draw_souls(c,&g,planes,&view);assert(!test_gu_calls && !draw_calls);
    forget_packets(c);assert(!soul_mesh.batch && !soul_mesh.bank);
    chars_prepare_soul(c);assert(soul_mesh.batch);
    printf("souls: all 29 phases, 3 visible each, exact draw/state; GU=%u->%u, pose samples=%u->0; all culled=0 GU\n",
           before,after,samples);
}
int main(int argc,char **argv)
{
    Fixture a,b;Chars cans={0},health={0};synthetic(&cans,&a);synthetic(&health,&b);check(&cans,&health);root_checks(&cans);
    /* Two-bone models must use the ordinary renderer without stale state. */
    cans.chars[0].nbones=2;root_checks(&cans);cans.chars[0].nbones=1;
    forget_packets(&cans);forget_lod(&cans);forget_packets(&health);forget_lod(&health);
    if(argc==3) {
        cans=(Chars){0};health=(Chars){0};load(&cans,argv[1]);load(&health,argv[2]);check(&cans,&health);
        root_checks(&cans);root_checks(&health);soul_checks(&health);
        forget_packets(&cans);forget_lod(&cans);forget_packets(&health);forget_lod(&health);free(cans.base);free(health.base);
    }
    puts("pickup batching checks passed");return 0;
}
