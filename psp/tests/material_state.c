#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "material_state_reference.inc"
static unsigned cases,old_calls,new_calls;
static uint64_t draw(Chars *c,unsigned ci,unsigned mode,int reference,unsigned *calls)
{
    record_reset();forget_packets(c);chars_frame_begin();chars_world_frustum(NULL);
    float root[16];m_ident(root);root[3]=(int)(mode%5)-2.f;root[11]=17.f;
    float planes[6][4]={{1,0,0,mode&1 ? 0:500},{-1,0,0,500},{0,1,0,500},{0,-1,0,500},{0,0,1,500},{0,0,-1,500}};
    float forward[3]={.3f,.1f,1.f};unsigned short map[256];
    assert(c->h->n_tex<256);for(unsigned i=0;i<256;i++)map[i]=(mode&4) && c->h->n_tex ? (i+1)%c->h->n_tex:i;
    if(mode==31)map[0]=c->h->n_tex; /* Invalid texture skip, before cull state. */
    material_planes=mode&1 ? planes:NULL;material_selective=!!(mode&2);
    background_planes=mode==30 ? planes:NULL;
    material_sort_forward=mode&8 ? forward:NULL;
    external_pixels=mode&16 ? (void *)c->base:NULL;external_width=external_height=32;
    chars_fade_begin(mode%3==0 ? .4f:1.f);
    float alpha=mode%5==0 ? .5f:1.f;int pass=mode%3-1;
    if(reference)material_reference(c,ci,root,NULL,0,mode*.375f,alpha,map,pass);
    else chars_draw_material_pass(c,ci,root,NULL,0,mode*.375f,alpha,map,pass);
    *calls=test_gu_calls;
    material_planes=background_planes=NULL;material_sort_forward=NULL;external_pixels=NULL;material_selective=0;
    chars_fade_end();
    /* The following renderer must observe the same cleanup state. */
    chars_draw_one_xf(c,ci,root,0,3.f);chars_frame_end();return draw_hash;
}
static void check_material(Chars *c)
{
    for(unsigned ci=0;ci<c->h->n_chars;ci++)for(unsigned mode=0;mode<32;mode++) {
        unsigned before,after;uint64_t a=draw(c,ci,mode,1,&before),b=draw(c,ci,mode,0,&after);
        if(a!=b){fprintf(stderr,"material mismatch ci=%u mode=%u\n",ci,mode);abort();}
        assert(after<=before);old_calls+=before;new_calls+=after;cases++;
    }
}
static void check_spray_hud_light(void)
{
    Fixture f;Chars c={0};synthetic(&c,&f);
    struct {SkinVert v;float n[3];} vertices[3]={0};
    for(unsigned i=0;i<3;i++) {
        vertices[i].v.color=i ? 0xff00b200:0xffffffff;
        vertices[i].v.pad=1;
        vertices[i].n[2]=i==2 ? -1.f:1.f;
    }
    c.verts=vertices;c.vert_stride=sizeof vertices[0];
    f.batch[0].flags=0x1008;
    float model[1][16];m_ident(model[0]);
    /* An active world light must survive the HUD draw without tinting it. */
    CharLight city={{1,0,0},1,.25f,{0xffff0000,0},0};
    chars_scene_lighting(&city,NULL);
    chars_spray_hud_lighting(1);
    DrawVert *v=skin_batch(&c,c.chars,c.batch,model);
    assert(v[0].color==0xffffffff && v[1].color==0xff00b200 && v[2].color==0xff005900);
    chars_spray_hud_lighting(0);
    CharLight dim_rank={{1,-1,-1},.5f,.5f,{0xffffffff,0},1};
    model[0][0]=model[0][5]=model[0][10]=.025f;
    chars_hud_normal_lighting(&dim_rank);v=skin_batch(&c,c.chars,c.batch,model);
    assert(v[0].color==0xff828282 && v[1].color==0xff005b00 && v[2].color==0xff005900);
    chars_hud_normal_lighting(NULL);assert(scene_light[0]==&city);
    chars_scene_lighting(NULL,NULL);
}
int main(int argc,char **argv)
{
    check_spray_hud_light();
    Fixture f;Chars c;synthetic(&c,&f);f.h.n_chars=1;f.model[0].nbones=4;
    for(unsigned config=0;config<16;config++) {
        for(unsigned i=0;i<4;i++)f.batch[i].flags=(config&7)|(config&8 ? (16|((i%3)<<5)|((i%2)<<8)):0);
        check_material(&c);forget_packets(&c);forget_preparation(&c);
    }
    for(int i=1;i<argc;i++) {
        load(&c,argv[i]);check_material(&c);forget_packets(&c);forget_preparation(&c);free(c.base);
    }
    assert(new_calls<old_calls);
    printf("material state checks passed cases=%u GU calls=%u->%u identical geometry/order/effective state\n",cases,old_calls,new_calls);return 0;
}
