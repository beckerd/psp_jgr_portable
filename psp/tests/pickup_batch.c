/* Exercise the actual pickup loop extracted from main.c by the test runner. */
#include <assert.h>
#define CHAR_GE_SKINNING 1
#define JGR_TEST_GUM_MODEL 1
static void sceKernelDcacheWritebackAll(void){}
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
static uint64_t run(Chars *c,Chars *health,int scoped,int mixed,float opacity,unsigned *calls,unsigned *palettes)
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
    const float eye[3]={0};const float planes[6][4]={{1,0,0,500},{-1,0,0,500},{0,1,0,500},{0,-1,0,500},{0,0,1,500},{0,0,-1,500}};
    record_reset();chars_frame_begin();chars_fade_begin(opacity);
    if(scoped)cans_draw(&g,c,health,eye,planes,NULL);else cans_draw_reference(&g,c,health,eye,planes,NULL);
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
        uint64_t a=run(c,health,0,mixed,opacity,&before,&pb),b=run(c,health,1,mixed,opacity,&after,&pa);
        assert(a==b && after<before && pa<pb);
        printf("pickup mixed=%u faded=%u GU=%u->%u palettes=%u->%u equivalent=1\n",mixed,faded,before,after,pb,pa);
    }
    Graffiti empty={0};const float eye[3]={0},planes[6][4]={{0}};
    record_reset();cans_draw(&empty,c,health,eye,planes,NULL);
    assert(!test_gu_calls && !actor_scope_bank && !actor_scope_open);
}
int main(int argc,char **argv)
{
    Fixture a,b;Chars cans={0},health={0};synthetic(&cans,&a);synthetic(&health,&b);check(&cans,&health);
    forget_packets(&cans);forget_lod(&cans);forget_packets(&health);forget_lod(&health);
    if(argc==3) {
        cans=(Chars){0};health=(Chars){0};load(&cans,argv[1]);load(&health,argv[2]);check(&cans,&health);
        forget_packets(&cans);forget_lod(&cans);forget_packets(&health);forget_lod(&health);free(cans.base);free(health.base);
    }
    puts("pickup batching checks passed");return 0;
}
