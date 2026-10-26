/* Production rendering against the pre-change paths with moving roots/views. */
#include "pose_sample.h"
static unsigned sampled;
void counted_sample_pose(const Chars *,const JgcChar *,int,float,unsigned,CharPose *);
static void counted_sample_span(CharSampleSpan *span,unsigned bone,CharPose *pose)
{sampled++;chars_sample_span(span,bone,pose);}
#define chars_sample_span counted_sample_span
#define chars_sample_pose counted_sample_pose
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#undef chars_sample_pose
#undef chars_sample_span
void chars_sample_pose(const Chars *,const JgcChar *,int,float,unsigned,CharPose *);
void counted_sample_pose(const Chars *c,const JgcChar *ch,int m,float f,unsigned b,CharPose *p)
{sampled++;chars_sample_pose(c,ch,m,f,b,p);}
#include "../src/graffiti_arrow.c"
#include "effects_reference.inc"
static unsigned seed=12345;
static float random_value(void){seed=seed*1664525u+1013904223u;return (float)(seed>>8)/16777216.f;}
static void moving_root(float root[16],unsigned i)
{
    float pos[3]={sinf(i*.13f)*100,cosf(i*.071f)*30,-40-i*.7f};
    float scale[3]={i%3 ? 1:-.8f,.8f+(i%7)*.2f,1.1f};int angle[3]={(int)i*107,(int)i*591,(int)i*19};
    chars_local_matrix(root,0,pos,angle,scale);
}
static void mist_checks(Chars *c)
{
    forget_preparation(c);unsigned cached_samples=0,normal_samples=0;
    for(unsigned i=0;i<160;i++) {
        float root[16];moving_root(root,i);float frame=i<120 ? 0:((i/10)%2 ? 3.25f:0);
        chars_frame_begin();record_reset();unsigned before=sampled;
        chars_draw_effect(c,0,root,frame,1);normal_samples+=sampled-before;
        uint64_t reference=draw_hash;unsigned calls=draw_calls,tris=draw_triangles;chars_frame_end();
        chars_frame_begin();record_reset();before=sampled;
        chars_draw_fixed_effect(c,0,root,frame,1);cached_samples+=sampled-before;
        assert(!fixed_effect_scope && draw_hash==reference && draw_calls==calls && draw_triangles==tris);
        chars_frame_end();
    }
    assert(cached_samples<normal_samples/8);
    forget_preparation(c);assert(!fixed_effect.bank);
    float root[16];moving_root(root,20);chars_frame_begin();record_reset();unsigned before=sampled;
    chars_draw_fixed_effect(c,0,root,0,1);assert(sampled-before==c->chars[0].nbones);chars_frame_end();
    printf("fixed mist: %u -> %u bone samples; 160 moving/mirrored roots, fractional fallback poses, exact geometry/state\n",normal_samples,cached_samples);
}
static void arrows_checks(Chars *c)
{
    assert(arrow_prepare(c));unsigned visible=0,culled=0;
    for(unsigned i=0;i<3000;i++) {
        float view[16],parent[16],descriptor[6],a[16],b[16];moving_root(view,i);moving_root(parent,i+37);
        for(unsigned k=0;k<6;k++)descriptor[k]=(random_value()-.5f)*(k<3 ? 50:4);
        const float *p=i%2 ? parent:NULL;
        graffiti_arrow_billboard(descriptor,p,view,a);billboard_reference(descriptor,p,view,b);
        assert(!memcmp(a,b,sizeof a));
        /* Standard and oblique projection planes, moving through all edges. */
        float projection[16]={1.1f,0,0,0,0,1.7f,0,0,0,0,-1.01f,-16,0,0,-1,0};
        if(i%3==0){projection[1]=.2f;projection[4]=-.1f;projection[12]=.01f;}
        chars_arrow_projection(projection);m_ident(a);
        a[0]=descriptor[3];a[5]=descriptor[4];a[10]=descriptor[5];
        a[3]=(random_value()-.5f)*800;a[7]=(random_value()-.5f)*500;a[11]=(random_value()-.1f)*-500;
        float frame=i%120+(i%4)*.25f;int model=i%2;
        chars_frame_begin();record_reset();chars_arrows_begin();
        arrow_draw_reference(c,model,a,frame);chars_arrows_end();
        uint64_t expected=draw_hash;unsigned calls=draw_calls,tris=draw_triangles;chars_frame_end();
        chars_frame_begin();record_reset();chars_arrows_begin();chars_draw_arrow(c,model,a,frame);chars_arrows_end();
        assert(expected==draw_hash && calls==draw_calls && tris==draw_triangles);
        if(calls)visible++;else culled++;chars_frame_end();
    }
    assert(visible && culled);
    printf("arrows: 3000 moving cameras/roots; %u visible, %u culled; bit-identical billboards, geometry/state and edge decisions\n",visible,culled);
}
int main(int argc,char **argv)
{
    Fixture f;Chars c={0};synthetic(&c,&f);mist_checks(&c);forget_packets(&c);
    if(argc==3) {
        c=(Chars){0};load(&c,argv[1]);mist_checks(&c);forget_packets(&c);free(c.base);
        c=(Chars){0};load(&c,argv[2]);arrows_checks(&c);forget_packets(&c);free(c.base);
    }
    puts("effects preparation checks passed");return 0;
}
