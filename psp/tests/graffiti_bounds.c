#define main graffiti_fixture_main
#include "graffiti_render.c"
#undef main
#include "pose_sample.h"
#include <stddef.h>
typedef struct {
    JgcHeader h;JgcMotion motion;JgcChan channels[3];
    float positions[3][2][3],scales[3][2][3];short angles[3][2][3];
} MotionFixture;
static unsigned random_seed=567;
static float random_float(void){random_seed=random_seed*1664525u+1013904223u;return (float)(random_seed>>8)/16777216.f;}
static void root_for(float root[16],unsigned i)
{
    float pos[3]={(random_float()-.5f)*1200,(random_float()-.5f)*600,(random_float()-.5f)*800};
    float scale[3]={i%3 ? 1.3f:-1.3f,.5f+random_float()*2,1.2f};int angles[3]={(int)i*733,(int)i*1253,-(int)i*89};
    chars_local_matrix(root,0,pos,angles,scale);
}
static void no_false_reject(const GfoTemplate *t,const CharPose *pose,const float root[16],float radius,const float planes[6][4])
{
    Chars bank={.bones=(void *)gfo_bones(t)};JgcChar ch={.nbones=t->nbones};float mats[64][16];
    chars_pose_mesh_matrices(&bank,&ch,pose,root,mats);
    const GfoVertex *src=gfo_vertices(t);int all_out=0;
    for(unsigned plane=0;plane<6;plane++) {
        int outside=1;
        for(unsigned v=0;v<t->nvertex;v++) {
            const float *p=src[v].pos,*m=mats[src[v].bone];float xyz[3];
            for(unsigned a=0;a<3;a++)xyz[a]=m[a*4]*p[0]+m[a*4+1]*p[1]+m[a*4+2]*p[2]+m[a*4+3];
            const float *q=planes[plane];float d=q[0]*xyz[0]+q[1]*xyz[1]+q[2]*xyz[2]+q[3];
            if(d>=0)outside=0;
        }
        all_out|=outside;
    }
    assert(gfo_bound_visible(radius,root,planes) || all_out);
}
int main(void)
{
    GfoTemplate *t=calloc(1,sizeof *t+3*sizeof(JgcBone)+9*sizeof(GfoVertex));assert(t);
    t->nbones=3;t->nvertex=9;JgcBone *bones=(void *)gfo_bones(t);GfoVertex *v=(void *)gfo_vertices(t);
    for(unsigned b=0;b<3;b++) {
        bones[b]=(JgcBone){.parent=b?(int)b-1:-1,.pos={b*2,1,0},.scl={1,1,1},.ev=b?0:4};
        for(unsigned k=0;k<3;k++)v[b*3+k]=(GfoVertex){.u=k*.5f,.v=b*.2f,.pos={k==1?12:0,k==2?5:0,1},.bone=b};
    }
    MotionFixture data={.h={.n_chars=1,.n_motions=1,.off_keys=0},.motion={.nframes=2,.chan0=offsetof(MotionFixture,channels)}};
    for(unsigned b=0;b<3;b++) {
        data.channels[b]=(JgcChan){.npos=2,.off_pos=offsetof(MotionFixture,positions)+b*24,
            .nscl=2,.off_scl=offsetof(MotionFixture,scales)+b*24,.nang=2,.off_ang=offsetof(MotionFixture,angles)+b*12};
        for(unsigned k=0;k<2;k++)for(unsigned a=0;a<3;a++) {
            data.positions[b][k][a]=(k?1.f:-1.f)*(b+1)*(a+1)*3;
            data.scales[b][k][a]=(a==1?-1:1)*(k?1.8f:.7f);
            data.angles[b][k][a]=(short)(b*12000+k*22000+a*9000);
        }
    }
    /* Missing tag channels must use the tag's bind TRS. */
    data.channels[2].npos=0;
    JgcChar ch={.nbones=3,.nmotions=1};Chars owner={.h=&data.h,.base=(void *)&data,.motions=&data.motion,.chars=&ch,.bones=bones};
    float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
    float vertices=gfo_vertex_radius(t),radius=gfo_pose_radius(t,vertices,&owner,0,NULL);assert(isfinite(radius));
    for(unsigned i=0;i<2000;i++) {
        float root[16];root_for(root,i);CharSampleCursor cursor;CharPose pose[64];
        chars_sample_prepare(&owner,&ch,0,(i%251)*.013f,&cursor);
        for(unsigned b=0;b<3;b++)chars_sample_prepared(&cursor,b,pose+b);
        no_false_reject(t,pose,root,radius,planes);
        /* Custom completed/blended pose outside the native animation bound. */
        pose[1].pos[0]+=80*random_float();pose[2].scl[2]*=3;
        float live=gfo_pose_radius(t,vertices,NULL,-1,pose);
        no_false_reject(t,pose,root,live,planes);
    }
    GfoObject o={.handle=1,.tpl=t,.progress={.started=1,.stroke=1}};
    float root[16];memcpy(root,identity,sizeof root);root[3]=10000;
    reset();unsigned before=pose_calls;
    gfo_draw_actor_clipped(&o,images,&owner,0,0,0,root,planes);
    assert(pose_calls==before && !draws && !gu_used && !test_tex_images && o.draw_bounds.valid==3);
    /* Cached local bounds follow a moving root back into view. */
    memcpy(root,identity,sizeof root);reset();
    gfo_draw_actor(&o,images,&owner,0,0,0,root);uint64_t h=actual_hash;unsigned count=actual_vertices;
    reset();gfo_draw_actor_clipped(&o,images,&owner,0,0,0,root,planes);
    assert(draws && actual_hash==h && actual_vertices==count);
    CharPose input[20]={0};for(unsigned b=0;b<20;b++){input[b].scl[0]=input[b].scl[1]=input[b].scl[2]=1;input[b].keyed=7;}
    input[1].pos[0]=5;input[2].ang[2]=18000;
    reset();gfo_draw_actor_pose(&o,images,input,root);h=actual_hash;count=actual_vertices;
    reset();gfo_draw_actor_pose_clipped(&o,images,input,root,planes);assert(actual_hash==h && actual_vertices==count);
    root[3]=-10000;reset();before=pose_calls;gfo_draw_actor_pose_clipped(&o,images,input,root,planes);
    assert(pose_calls==before && !draws && !gu_used && !test_tex_images);
    root[3]=0;root[0]=NAN;assert(gfo_bound_visible(radius,root,planes));root[0]=1;
    planes[5][1]=NAN;assert(gfo_bound_visible(radius,root,planes));planes[5][1]=0;
    assert(gfo_bound_visible(INFINITY,root,planes));
    GfoWorld world={0};world.objects[0]=o;gfo_reset(&world);assert(!world.objects[0].draw_bounds.valid);
    free(t);puts("attached paint checks passed: 4000 animated/moving/mirrored bound cases, visible geometry unchanged, no pose/GU work offscreen, uncertainty draws, reset clears cache");
}
