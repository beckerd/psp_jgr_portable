/* Reject before billboard/pose construction, against the original draw path. */
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "../src/graffiti_arrow.c"
#include "effects_reference.inc"
static unsigned seed=91237,checked,rejected,visible;
static float random_value(void){seed=seed*1664525u+1013904223u;return (float)(seed>>8)/16777216.f;}
static void projection(unsigned i)
{
    float p[16]={1.1f,0,0,0,0,1.7f,0,0,0,0,-1.01f,-16,0,0,-1,0};
    if(i%3==0){p[1]=.2f;p[4]=-.1f;p[12]=.01f;}
    chars_arrow_projection(p);
}
static void case_check(Chars *c,int model,const float descriptor[6],const float view[16],float frame)
{
    float root[16];billboard_reference(descriptor,NULL,view,root);
    chars_frame_begin();record_reset();chars_arrows_begin();
    arrow_draw_reference(c,model,root,frame);chars_arrows_end();
    uint64_t hash=draw_hash;unsigned calls=draw_calls,tris=draw_triangles;chars_frame_end();
    chars_frame_begin();record_reset();chars_arrows_begin();chars_arrow_early_mode(1);
    int keep=chars_arrow_world_visible(c,model,descriptor,view,frame);
    if(keep){graffiti_arrow_billboard(descriptor,NULL,view,root);chars_draw_arrow(c,model,root,frame);}
    chars_arrows_end();
    assert(hash==draw_hash && calls==draw_calls && tris==draw_triangles);
    if(!keep){assert(!calls);rejected++;}else if(calls)visible++;
    chars_frame_end();checked++;
}
static int world_reference(Chars *c,const Graffiti *g,const float view[16],const float eye[3],int hidden,const ObjectView *objects)
{
    if(hidden || !c || !c->h || !g)return 0;
    float identity[16];m_ident(identity);chars_arrows_begin();set_view(identity);int admitted=0;
    for(int i=0;i<g->n;i++) {
        if(g->mg_active && g->near==i)continue;
        const Spot *s=g->spots+i;if(!object_tag_visible(objects,s->x,s->y,s->z))continue;
        float root[16];int model=graffiti_arrow_model(s,view,eye,root);if(model<0)continue;
        arrow_draw_reference(c,model,root,s->arrow_frame);admitted++;
    }
    chars_arrows_end();set_view(view);return admitted;
}
static void world_pair(Chars *c,Graffiti *g,unsigned tick,const float eye[3])
{
    float view[16];int angle[3]={(int)(tick%5)*311,(int)tick*2137,0};float scale[3]={1,1,1};
    chars_local_matrix(view,0,eye,angle,scale);
    for(unsigned a=0;a<3;a++)view[a*4+3]=-(view[a*4]*eye[0]+view[a*4+1]*eye[1]+view[a*4+2]*eye[2]);
    projection(tick);
    for(int i=0;i<g->n;i++){g->spots[i].arrow_frame=tick*.75f+(i%13)*.25f;g->spots[i].required=(tick+i)%2;}
    ObjectView objects;object_view_setup(&objects,1,eye,(const float[3]){0,0,1},1,1);
    const ObjectView *object=tick%2 ? &objects:NULL;
    uint64_t expected=0;unsigned calls=0,triangles=0;int admitted=0;
    for(unsigned mode=0;mode<3;mode++) {
        chars_arrow_early_mode(mode==1);record_reset();chars_frame_begin();
        CharArrowProfile before,after;chars_arrow_totals(&before);
        int n=mode==0 ? world_reference(c,g,view,eye,tick%13==0,object):graffiti_arrows_draw_view(c,g,view,eye,tick%13==0,object);
        chars_arrow_totals(&after);
        assert(after.requests-before.requests==(unsigned)n);
        /* Following visible arrow observes any leaked matrices or GU state. */
        float root[16];m_ident(root);root[11]=-100;
        chars_arrows_begin();chars_draw_arrow(c,0,root,3.5f);chars_arrows_end();
        if(!mode){expected=draw_hash;calls=draw_calls;triangles=draw_triangles;admitted=n;}
        else assert(expected==draw_hash && calls==draw_calls && triangles==draw_triangles && admitted==n);
        chars_frame_end();
    }
}
static void (*world_check)(Chars *,Graffiti *,unsigned,const float[3])=world_pair;
static void real_world(Chars *c,const char *name)
{
    FILE *f=fopen(name,"rb");assert(f);char magic[4];unsigned count;
    assert(fread(magic,4,1,f)==1 && !memcmp(magic,"SPT6",4) && fread(&count,4,1,f)==1 && count<4096);
    Graffiti g={.n=count,.spots=calloc(count,sizeof(Spot)),.near=-1};assert(g.spots);
    for(unsigned i=0;i<count;i++) {
        unsigned ai[2],extra[2];float v[40];Spot *s=g.spots+i;
        assert(fread(ai,8,1,f)==1 && fread(v,sizeof v,1,f)==1 && fread(extra,8,1,f)==1 && extra[1]<=7);
        assert(fseek(f,extra[1]*sizeof(SprayAnchor),SEEK_CUR)==0);
        s->source=calloc(1,sizeof(SpotSource));assert(s->source && fread(s->source,sizeof(SpotSource),1,f)==1);
        assert(s->source->nvolume<=5 && fseek(f,s->source->nvolume*176,SEEK_CUR)==0);
        s->active=1;s->x=v[1];s->y=v[2];s->z=v[3];
    }
    assert(fgetc(f)==EOF);fclose(f);
    for(unsigned tick=0;tick<120;tick++) {
        const Spot *s=g.spots+tick%count;
        float eye[3]={s->x+300*sinf(tick),s->y+40,s->z+300*cosf(tick)};
        world_check(c,&g,tick,eye);
    }
    printf("world bank %s: %u placements, 120 moving views, reference/early/restored exact\n",name,count);
    for(unsigned i=0;i<count;i++)free(g.spots[i].source);free(g.spots);
}
#ifndef JGR_TEST_ARROW_SHARED
int main(int argc,char **argv)
{
    assert(argc==7);Chars c={0};load(&c,argv[1]);assert(arrow_prepare(&c));
    for(unsigned i=0;i<12000;i++) {
        float view[16],descriptor[6],pos[3],scale[3]={1,1,1};int angle[3];
        for(unsigned a=0;a<3;a++){descriptor[a]=(random_value()-.5f)*3000;descriptor[a+3]=(random_value()-.5f)*6;pos[a]=(random_value()-.5f)*2000;angle[a]=random_value()*65536;}
        if(i%11==0)descriptor[3+i%3]=0;
        chars_local_matrix(view,0,pos,angle,scale);projection(i);
        /* Cancellation-heavy centers retain an intentionally larger guard. */
        if(i%7==0)for(unsigned a=0;a<3;a++){descriptor[a]*=10000;view[a*4+3]=-(view[a*4]*descriptor[0]+view[a*4+1]*descriptor[1]+view[a*4+2]*descriptor[2])+(random_value()-.5f)*800;}
        float frame=(int)(i%360)-120.f+(i%4)*.25f;
        case_check(&c,i%2,descriptor,view,frame);
    }
    assert(rejected>1000 && visible>100);
    unsigned counts[6];chars_arrow_early_totals(counts);
    assert(counts[1]==rejected && counts[4]==rejected*3 && counts[5]==rejected*2 && !counts[2]);
    float view[16],descriptor[6]={10000,0,-50,1,1,1};m_ident(view);projection(0);
    chars_arrow_early_mode(1);
    chars_arrow_projection(NULL);assert(chars_arrow_world_visible(&c,0,descriptor,view,0));projection(0);
    assert(chars_arrow_world_visible(&c,2,descriptor,view,0));
    assert(chars_arrow_world_visible(&c,0,descriptor,view,NAN));
    descriptor[0]=NAN;assert(chars_arrow_world_visible(&c,0,descriptor,view,0));descriptor[0]=10000;
    arrow_enabled=0;assert(chars_arrow_world_visible(&c,0,descriptor,view,0));arrow_enabled=1;
    material_planes=(const float (*)[4])view;assert(chars_arrow_world_visible(&c,0,descriptor,view,0));material_planes=NULL;
    /* Release/reload at the same Chars address must rebuild the envelope. */
    forget_packets(&c);assert(arrow_cache.bank!=&c);case_check(&c,0,descriptor,view,119.75f);
    for(int i=2;i<argc;i++)real_world(&c,argv[i]);
    printf("early arrows: %u cases, %u rejected before billboard/pose, %u visible; exact geometry/state, fallback and reload checks passed\n",checked,rejected,visible);
    forget_packets(&c);free(c.base);return 0;
}
#endif
