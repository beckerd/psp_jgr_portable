#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
static unsigned seed=0x6ae12345u,cases,removed,source_triangles;
static float random_float(void)
{seed=seed*1664525u+1013904223u;return (float)(seed>>8)/16777216.f;}
static void check_clipper(void)
{
    DrawVert v[129];unsigned short ix[1200];
    for(unsigned frame=0;frame<1800;frame++) {
        unsigned nv=4+frame%126,ni=6+(frame%199)*6;
        float planes[6][4]={{1,0,0,1},{-1,0,0,1},{0,1,0,1},{0,-1,0,1},{0,0,1,1},{0,0,-1,1}};
        float scale=frame%7==0 ? 100000.f:1.f;
        for(unsigned k=0;k<nv;k++)v[k]=(DrawVert){.u=random_float(),.v=random_float(),.color=seed,
            .x=(random_float()-.5f)*4*scale,.y=(random_float()-.5f)*4*scale,.z=(random_float()-.5f)*4*scale};
        for(unsigned k=0;k<ni;k++)ix[k]=(unsigned short)(random_float()*nv);
        for(unsigned p=0;p<6;p++) {
            planes[p][3]*=scale;
            if(frame%3==1)planes[p][(p/2+1)%3]=(random_float()-.5f)*.25f;
        }
        if(frame%11==0)for(unsigned k=0;k<nv;k++)v[k].x=(k%3 ? 1:-1)*scale;
        if(frame%13==0)v[0].x=NAN;
        if(frame%17==0)planes[3][1]=INFINITY;
        unsigned mask=frame%64;
        record_reset();unsigned expected=draw_clipped_material(v,ix,ni,planes,mask);
        uint64_t hash=draw_hash;unsigned calls=draw_calls;
        record_reset();chars_material_classify_mode(1);
        unsigned actual=draw_classified_material(v,ix,ni,nv,planes,mask);
        if(actual!=expected || draw_hash!=hash || draw_calls!=calls){fprintf(stderr,"clip mismatch frame=%u mask=%u\n",frame,mask);abort();}
        cases++;
    }
}
static void check_bank(Chars *c)
{
    const CharLight light={{-1,-.71f,-1},.95f,.47f,{0xffffffffu,0},0};
    for(unsigned ci=0;ci<c->h->n_chars;ci++)for(unsigned frame=0;frame<40;frame++) {
        uint64_t expected=0;unsigned before[6];chars_material_classify_totals(before);
        for(unsigned mode=0;mode<2;mode++) {
            record_reset();chars_frame_begin();chars_material_classify_mode(mode);
            chars_scene_lighting(&light,NULL);
            float root[16];m_ident(root);root[3]=(frame%5-2.f)*25;root[11]=frame*3;
            if(frame%3==0)root[0]=-1;
            float planes[6][4]={{1,0,0,20},{-1,0,0,20},{0,1,0,50},{0,-1,0,50},{0,0,1,100},{0,0,-1,100}};
            chars_world_frustum(NULL);material_planes=planes;material_selective=1;
            chars_draw_material_pass(c,ci,root,NULL,0,frame*.375f,frame%4 ? 1.f:.5f,NULL,-1);
            material_planes=NULL;material_selective=0;chars_scene_lighting(NULL,NULL);chars_frame_end();
            if(!mode)expected=draw_hash;
            else if(draw_hash!=expected){fprintf(stderr,"bank mismatch ci=%u frame=%u\n",ci,frame);abort();}
        }
        unsigned after[6];chars_material_classify_totals(after);
        source_triangles+=after[1]-before[1];removed+=after[3]-before[3]+after[4]-before[4];cases++;
    }
}
int main(int argc,char **argv)
{
    check_clipper();
    for(int i=1;i<argc;i++) {
        Chars c={0};load(&c,argv[i]);check_bank(&c);forget_packets(&c);forget_preparation(&c);free(c.base);
    }
    assert(argc==1 || (removed && source_triangles));
    printf("material classification checks passed cases=%u real_bank_triangles=%u clipper_calls_removed=%u; exact vertices, draw boundaries, order and state\n",cases,source_triangles,removed);
    return 0;
}
