#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "pose_sample.h"
#include "ped_render_job.h"
#define TEST_REFERENCE_POSE
#define TEST_REFERENCE_SKIN
#include "performance_reference.inc"
static unsigned rng=17;
static unsigned random_u(void){rng=rng*1664525u+1013904223u;return rng;}
static float number(void){return ((int)(random_u()%20001)-10000)*.03125f;}
int main(void)
{
    struct {JgcChan chan[8];float pos[5][3];short ang[5][3];float scl[5][3];} keys={0};
    JgcBone bones[8]={0};JgcHeader header={0};JgcMotion motion={5,0};
    JgcChar model={.nbones=8,.nmotions=1};Chars bank={.h=&header,.chars=&model,.bones=bones,.motions=&motion,.base=(void *)&keys};
    unsigned samples=0,chunks=0;
    for(unsigned k=0;k<5;k++)for(unsigned c=0;c<3;c++){keys.pos[k][c]=number();keys.scl[k][c]=number();keys.ang[k][c]=(short)random_u();}
    for(unsigned b=0;b<8;b++) {
        bones[b].ev=random_u();
        for(unsigned c=0;c<3;c++){bones[b].pos[c]=number();bones[b].scl[c]=number();bones[b].ang[c]=(int)random_u();}
        keys.chan[b]=(JgcChan){b&1 ? 3:0,offsetof(typeof(keys),pos),b&2 ? 5:0,offsetof(typeof(keys),ang),b&4 ? 1:0,offsetof(typeof(keys),scl)};
    }
    float special[]={0.f,-0.f,-.1f,.1f,1.f,4.99999f,5.f,10.f,-10.f,-1234.75f,FLT_MAX,-FLT_MAX};
    for(unsigned i=0;i<2000;i++) {
        float frame=i<sizeof special/sizeof *special ? special[i]:number();
        motion.nframes=i%13;
        CharSampleCursor cursor;chars_sample_prepare(&bank,&model,0,frame,&cursor);
        int n=motion.nframes ? motion.nframes:1;float f=fmodf(frame,(float)n);if(f<0)f+=n;
        int k=(int)f;float t=f-k;assert(cursor.k==k && cursor.k1==(k+1<n ? k+1:0) && !memcmp(&cursor.t,&t,4));
        for(unsigned b=0;b<8;b++) {
            CharPose a,before;memset(&a,0xa5,sizeof a);before=a;
            chars_sample_prepared(&cursor,b,&a);reference_sample(&cursor,b,&before);
            assert(!memcmp(&a,&before,sizeof a));samples++;
        }
        cursor.channels=NULL;CharPose a={0},b={0};chars_sample_prepared(&cursor,0,&a);reference_sample(&cursor,0,&b);assert(!memcmp(&a,&b,sizeof a));
    }
    struct {PedNativePlan p;PedNativeRun runs[64];PedNativePoint pos[256];} blob={0};
    blob.p.runs=offsetof(typeof(blob),runs);blob.p.positions=offsetof(typeof(blob),pos);
    for(unsigned trial=0;trial<1000;trial++) {
        PedMeJob a={0},b;
        a.phase=3;a.count=1;a.entry[0].plan=(void *)&blob;a.entry[0].bank=&bank;
        blob.p.nruns=0;unsigned used=0;
        while(used<256 && blob.p.nruns<64) {
            unsigned count=1+random_u()%100;if(count>256-used)count=256-used;
            blob.runs[blob.p.nruns++]=(PedNativeRun){random_u()%64,used,count,0};used+=count;
        }
        for(unsigned p=0;p<256;p++)blob.pos[p]=(PedNativePoint){number(),number(),number(),0};
        for(unsigned r=0;r<64;r++)for(unsigned k=0;k<16;k++)a.mats[r][k]=number();
        b=a;
        while(a.phase==3) {
            assert(!ped_render_step(&a) && !reference_skin(&b));
            assert(a.phase==b.phase && a.run==b.run && a.point==b.point);
            assert(!memcmp(a.world,b.world,sizeof a.world));chunks++;
        }
    }
    for(unsigned n=0;n<=PED_ME_MAX_ACTORS;n++) {
        unsigned end=ped_render_job_header_bytes(n);
        assert(!(end&63) && end>=offsetof(PedMeJob,entry)+n*sizeof(PedMeEntry) && end<=offsetof(PedMeJob,mats));
    }
    printf("pose/skinning checks passed: %u poses, %u bounded chunks, all descriptor cache ranges\n",samples,chunks);
}
