/* Original billboard arithmetic and complete world-arrow draws remain exact. */
#define JGR_TEST_ARROW_SHARED 1
#include "arrow_early.c"
static unsigned center_checks,world_checks;
static void compare_center(const float descriptor[6],const float view[16])
{
    float expected[16],actual[16];billboard_reference(descriptor,NULL,view,expected);
    if(!chars_arrow_world_billboard(descriptor,view,actual))graffiti_arrow_billboard(descriptor,NULL,view,actual);
    assert(!memcmp(expected,actual,sizeof expected));center_checks++;
}
static void math_checks(void)
{
    chars_arrow_center_mode(1);
    for(unsigned i=0;i<3000;i++) {
        float view[16],pos[3],scale[3]={1,1,1},descriptor[6];int angle[3];
        for(unsigned a=0;a<3;a++){pos[a]=(random_value()-.5f)*10000;angle[a]=random_value()*65536;descriptor[a]=(random_value()-.5f)*2000;descriptor[a+3]=(random_value()-.5f)*4;}
        chars_local_matrix(view,0,pos,angle,scale);
        if(i%3==0)for(unsigned a=0;a<3;a++){descriptor[a]*=10000;view[a*4+3]=-(view[a*4]*descriptor[0]+view[a*4+1]*descriptor[1]+view[a*4+2]*descriptor[2]);}
        compare_center(descriptor,view);unsigned before[6],after[6];chars_arrow_center_totals(before);
        compare_center(descriptor,view);chars_arrow_center_totals(after);assert(after[1]==before[1]+1);
        /* Scale is live, even with an identical cached translation. */
        descriptor[3+i%3]=i%2 ? -0.f:-1.75f;compare_center(descriptor,view);
        for(unsigned a=0;a<12;a++){view[a]=nextafterf(view[a],INFINITY);compare_center(descriptor,view);}
        for(unsigned a=0;a<3;a++){descriptor[a]=nextafterf(descriptor[a],INFINITY);compare_center(descriptor,view);}
        chars_arrow_center_mode(0);compare_center(descriptor,view);chars_arrow_center_mode(1);compare_center(descriptor,view);
    }
    float view[16],descriptor[6]={1,2,-100,1,1,1};m_ident(view);
    /* A reused stack address, signed zero, eviction, and generation wrap. */
    for(unsigned round=0;round<3;round++)for(unsigned i=0;i<300;i++){descriptor[0]=i;descriptor[1]=i%2 ? -0.f:0.f;compare_center(descriptor,view);}
    arrow_center_epoch=~0u;view[3]=17;compare_center(descriptor,view);assert(arrow_center_epoch==1);
    view[4]=NAN;compare_center(descriptor,view);view[4]=0;
    descriptor[1]=INFINITY;compare_center(descriptor,view);descriptor[1]=0;
    view[12]=NAN;compare_center(descriptor,view); /* Unused fourth row. */
    chars_arrow_center_totals((unsigned[6]){0});
}
static void center_world_pair(Chars *c,Graffiti *g,unsigned tick,const float eye[3])
{
    float view[16];int angle[3]={(int)(tick%5)*311,(int)tick*2137,0};float scale[3]={1,1,1};
    chars_local_matrix(view,0,eye,angle,scale);
    for(unsigned a=0;a<3;a++)view[a*4+3]=-(view[a*4]*eye[0]+view[a*4+1]*eye[1]+view[a*4+2]*eye[2]);
    projection(tick);chars_arrow_early_mode(0);
    g->mg_active=tick%7==0;g->near=tick%g->n;
    for(int i=0;i<g->n;i++) {
        Spot *s=g->spots+i;s->arrow_frame=tick*.75f+(i%13)*.25f;s->required=(tick+i)%2;
        s->active=(i+tick)%17!=0;s->tagged=(i+tick)%19==0;s->complete=(i+tick)%23==0;s->attached=(i+tick)%29==0;
    }
    ObjectView objects;object_view_setup(&objects,1,eye,(const float[3]){0,0,1},1,1);
    const ObjectView *object=tick%2 ? &objects:NULL;
    uint64_t expected=0;unsigned calls=0,triangles=0;int admitted=0;
    /* REF, EARLY, CACHE, BOTH, then reverse and restore BOTH. Compare to the original
       complete loop, including a following draw observing any leaked state. */
    for(unsigned mode=0;mode<9;mode++) {
        const unsigned policies[9]={0,1,2,3,3,2,1,0,3};
        chars_arrow_early_mode(policies[mode]&1);chars_arrow_center_mode(policies[mode]&2);record_reset();chars_frame_begin();
        int n=mode==0 ? world_reference(c,g,view,eye,tick%13==0,object):graffiti_arrows_draw_view(c,g,view,eye,tick%13==0,object);
        float root[16];m_ident(root);root[11]=-100;
        chars_arrows_begin();chars_draw_arrow(c,0,root,tick*.5f);chars_arrows_end();
        if(!mode){expected=draw_hash;calls=draw_calls;triangles=draw_triangles;admitted=n;}
        else assert(expected==draw_hash && calls==draw_calls && triangles==draw_triangles && admitted==n);
        chars_frame_end();
    }
    world_checks++;
}
int main(int argc,char **argv)
{
    assert(argc==7);math_checks();Chars c={0};load(&c,argv[1]);assert(arrow_prepare(&c));
    world_check=center_world_pair;
    for(int i=2;i<argc;i++)real_world(&c,argv[i]);
    unsigned work[6];chars_arrow_center_totals(work);
    assert(work[0]==work[1]+work[2]+work[4] && work[1]>6000 && work[3]>30000 && work[4]>0 && work[5]>0);
    printf("center cache: %u exact billboard checks, %u world views; queries=%u hits=%u computed=%u views=%u fallback=%u evictions=%u; input changes, toggles, animation, owner gates and state checks passed\n",center_checks,world_checks,work[0],work[1],work[2],work[3],work[4],work[5]);
    forget_packets(&c);free(c.base);return 0;
}
