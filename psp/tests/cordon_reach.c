/* The cordon marker's reach (cordon_reach.h) on a made-up one-node model and
   clip: the reach is the farthest corner over the frames asked, every corner
   of every member's marker lies in the member's sphere whatever its turn and
   scale, and a bank of another kind has no reach. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stddef.h>
#include "cordon_reach.h"

enum { FRAMES=120, CORNERS=7 };
static struct {
    JgcHeader h;JgcChar ch;JgcBone bone;JgcBatch batch;JgcMotion motion;JgcChan chan;
    float corners[CORNERS][6]; /* u, v, colour, x, y, z */
    float places[FRAMES][3],scales[FRAMES][3];short turns[FRAMES][3];
} model;
static unsigned state=11;
static float between(float low,float high)
{state=state*1664525u+1013904223u;return low+(high-low)*(float)(state>>8)/16777216.f;}

static Chars bank(void)
{
    memset(&model,0,sizeof model);memcpy(model.h.magic,"JGC1",4);
    model.h.n_chars=model.h.n_bones=model.h.n_batches=model.h.n_motions=1;model.h.n_verts=CORNERS;
    model.h.off_keys=0;
    model.ch=(JgcChar){.bone0=0,.nbones=1,.motion0=0,.nmotions=1};
    model.bone=(JgcBone){.parent=-1,.pos={.5f,-.25f,1},.scl={1.5f,.5f,2},.batch0=0,.nbatch=1};
    model.batch=(JgcBatch){.n_vert=CORNERS};
    model.motion=(JgcMotion){.nframes=FRAMES,.chan0=offsetof(__typeof__(model),chan)};
    model.chan=(JgcChan){.npos=FRAMES,.off_pos=offsetof(__typeof__(model),places),.nscl=FRAMES,.off_scl=offsetof(__typeof__(model),scales)};
    for(int k=0;k<CORNERS;k++)for(int axis=0;axis<3;axis++)model.corners[k][3+axis]=between(-4,4);
    for(int f=0;f<FRAMES;f++)for(int axis=0;axis<3;axis++) {
        model.places[f][axis]=between(-1,1);model.scales[f][axis]=between(.6f,1.2f);model.turns[f][axis]=(short)between(-30000,30000);
    }
    return (Chars){.base=(unsigned char *)&model,.h=&model.h,.chars=&model.ch,.bones=&model.bone,.batch=&model.batch,
        .motions=&model.motion,.verts=model.corners,.vert_stride=24};
}
static float farthest(int frames)
{
    float most=0;
    for(int f=0;f<frames;f++)for(int k=0;k<CORNERS;k++) {
        float d2=0;
        for(int axis=0;axis<3;axis++){float q=model.places[f][axis]+model.scales[f][axis]*model.corners[k][3+axis];d2+=q*q;}
        if(d2>most)most=d2;
    }
    return sqrtf(most);
}
static void multiply(float out[16],const float a[16],const float b[16])
{
    float r[16];
    for(int i=0;i<4;i++)for(int j=0;j<4;j++){r[i*4+j]=0;for(int k=0;k<4;k++)r[i*4+j]+=a[i*4+k]*b[k*4+j];}
    memcpy(out,r,sizeof r);
}
static void identity(float m[16]){for(int i=0;i<16;i++)m[i]=i%5 ? 0.f:1.f;}
/* A member's matrix as the draw makes it: place, turn about -z, y and -x, scale. */
static void member(float xf[16],const float pos[3],const float rot[3],const float scl[3])
{
    float r[16];identity(xf);xf[3]=pos[0];xf[7]=pos[1];xf[11]=pos[2];
    float cz=cosf(-rot[2]),sz=sinf(-rot[2]);identity(r);r[0]=cz;r[1]=-sz;r[4]=sz;r[5]=cz;multiply(xf,xf,r);
    float cy=cosf(rot[1]),sy=sinf(rot[1]);identity(r);r[0]=cy;r[2]=sy;r[8]=-sy;r[10]=cy;multiply(xf,xf,r);
    float cx=cosf(-rot[0]),sx=sinf(-rot[0]);identity(r);r[5]=cx;r[6]=-sx;r[9]=sx;r[10]=cx;multiply(xf,xf,r);
    identity(r);r[0]=scl[0];r[5]=scl[1];r[10]=scl[2];multiply(xf,xf,r);
}
static void members_hold(const Chars *c,float reach,int frames)
{
    for(unsigned trial=0;trial<400;trial++) {
        float pos[3]={between(-2000,2000),between(-50,150),between(-2000,2000)},rot[3]={between(-7,7),between(-7,7),between(-7,7)};
        float scl[3]={between(-6,6),between(-6,6),between(-6,6)},xf[16];
        if(trial%5==0)scl[0]=scl[1]=scl[2]=5.f;
        member(xf,pos,rot,scl);
        float radius=cordon_member_radius(reach,scl);
        for(int f=0;f<frames;f++) {
            CharSampleCursor cursor;CharPose pose;float local[16],world[16];
            chars_sample_prepare(c,c->chars,c->chars[0].nmotions ? 0:-1,(float)f,&cursor);chars_sample_prepared(&cursor,0,&pose);
            chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);multiply(world,xf,local);
            for(int k=0;k<CORNERS;k++) {
                float d2=0;const float *v=model.corners[k]+3;
                for(int axis=0;axis<3;axis++){const float *r=world+axis*4;float q=r[0]*v[0]+r[1]*v[1]+r[2]*v[2]+r[3]-pos[axis];d2+=q*q;}
                assert(sqrtf(d2)<=radius);
            }
        }
    }
}

int main(void)
{
    Chars c=bank();
    /* Place and scale keys alone, as the marker's clip has them: the reach is the farthest posed corner. */
    float reach=cordon_marker_reach(&c,FRAMES);
    assert(isfinite(reach) && fabsf(reach-farthest(FRAMES))<1e-4f && reach>3.f);
    members_hold(&c,reach,FRAMES);
    /* Only the frames asked count: a far key late in the clip is outside the first half. */
    model.places[100][0]=40.f;
    assert(fabsf(cordon_marker_reach(&c,FRAMES)-farthest(FRAMES))<1e-4f && cordon_marker_reach(&c,FRAMES)>30.f);
    assert(fabsf(cordon_marker_reach(&c,60)-farthest(60))<1e-4f && cordon_marker_reach(&c,60)<12.f);
    model.places[100][0]=.5f;
    /* With a turn in the clip the corners keep their lengths about the node's place. */
    model.chan.nang=FRAMES;model.chan.off_ang=offsetof(__typeof__(model),turns);
    float turning=cordon_marker_reach(&c,FRAMES);
    assert(isfinite(turning) && turning>3.f);
    members_hold(&c,turning,FRAMES);
    model.chan.nang=0;
    /* Without a clip the node's own place and scale pose the corners. */
    model.ch.nmotions=0;
    float rest=0;
    for(int k=0;k<CORNERS;k++) {
        float d2=0;
        for(int axis=0;axis<3;axis++){float q=model.bone.pos[axis]+model.bone.scl[axis]*model.corners[k][3+axis];d2+=q*q;}
        if(d2>rest)rest=d2;
    }
    assert(fabsf(cordon_marker_reach(&c,FRAMES)-sqrtf(rest))<1e-4f);
    members_hold(&c,sqrtf(rest),1);
    model.ch.nmotions=1;
    /* A member's sphere grows with its largest scale, whatever its sign; nothing is asked of a model without reach. */
    const float even[3]={5,5,5},uneven[3]={1,-7,2},none[3]={0,0,0};
    assert(fabsf(cordon_member_radius(2,even)-(10*1.01f+.05f))<1e-5f && fabsf(cordon_member_radius(2,uneven)-(14*1.01f+.05f))<1e-5f);
    assert(cordon_member_radius(2,none)==.05f && !isfinite(cordon_member_radius(INFINITY,even)) && !isfinite(cordon_member_radius(INFINITY,none)));
    /* Another kind of bank: more nodes, other corners, no model, a corner that is not a number. */
    model.ch.nbones=2;assert(isinf(cordon_marker_reach(&c,FRAMES)));model.ch.nbones=1;
    c.vert_stride=28;assert(isinf(cordon_marker_reach(&c,FRAMES)));c.vert_stride=40;assert(isinf(cordon_marker_reach(&c,FRAMES)));c.vert_stride=24;
    model.h.n_chars=0;assert(isinf(cordon_marker_reach(&c,FRAMES)));model.h.n_chars=1;
    Chars empty={0};assert(isinf(cordon_marker_reach(&empty,FRAMES)) && isinf(cordon_marker_reach(NULL,FRAMES)));
    model.corners[3][4]=NAN;assert(isinf(cordon_marker_reach(&c,FRAMES)));
    puts("cordon reach: ok");
    return 0;
}
