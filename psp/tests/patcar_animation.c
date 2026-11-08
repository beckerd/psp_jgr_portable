#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "patcar_animation.h"
#include "charpose.h"
#include "pose_sample.h"
static int trigger;
static int gang_triggered(Gang *g,const float *p){return trigger;}
float gang_riot_frame(const GangMember *m){assert(0);return 0;}
#include "production.inc"

static Chars bank;
static int car_model;
static signed char binding[16];
static const float route[3][3]={{0,160,0},{0,160,1000},{1000,160,1000}};
static const float speeds[3]={2,2,2};
static const int actions[3]={0,0,0};
static unsigned checked;

static Gang car(void)
{
    Gang g;gang_spawn_mover(&g,11,route,speeds,actions,3,0,NULL);
    trigger=1;mover_tick(&g,(float[3]){0},0,NULL,NULL);trigger=0;
    assert(!gang_mover_hidden(&g) && g.unit_state==13);
    return g;
}
static float displayed(const Gang *g)
{
    int motion=patcar_motion(g->unit_state,binding);
    return gang_render_frame(g,g->m,motion,&bank,car_model);
}
static void turns(void)
{
    for(int action=1;action<=10;action++) {
        Gang g=car();g.action=action;g.m[0].yaw=.35f;mover_apply_action(&g);
        int state=action&1?14:15;
        assert(g.unit_state==state && g.m[0].patcar.turn_action==action);
        /* Script changes to zero after entry must not change the latched
           turn. Rendering can be skipped for any number of these ticks. */
        g.action=0;g.state=0;
        for(int tick=0;tick<180;tick++) {
            g.dir[0]=sinf(tick*.02f);g.dir[2]=cosf(tick*.02f);
            mover_tick(&g,(float[3]){0},0,NULL,NULL);
            assert(!gang_render_resets_motion(&g));
            if(action<=8) {
                const float ends[]={10,10,13,13,16,16,21,21};
                float expected=fminf(g.m[0].frame,ends[action-1]);
                assert(g.unit_state==state && displayed(&g)==expected);
                assert(g.m[0].yaw==.35f);
            } else if(tick>22)assert(g.unit_state==(action==9?8:7));
            float before=g.m[0].frame;int old=g.m[0].motion;
            float a=displayed(&g),b=displayed(&g);
            assert(a==b && g.m[0].frame==before && g.m[0].motion==old);checked++;
        }
    }
    Gang g=car();g.action=5;mover_apply_action(&g);g.m[0].frame=15;
    g.action=6;mover_apply_action(&g);
    assert(g.unit_state==14 && g.m[0].frame==15 && g.m[0].patcar.turn_action==5);
    g.action=11;mover_apply_action(&g);
    assert(g.unit_state==11 && g.m[0].frame==0);
    g.state=0;g.dir[0]=1;g.dir[2]=0;
    for(int i=0;i<34;i++)mover_tick(&g,(float[3]){0},0,NULL,NULL);
    assert(g.unit_state==13 && fabsf(g.m[0].yaw-1.57079632679f)<.0001f);
    /* Route action 14 is a collision response, never an instruction to
       start animation state 14. It previously sent waiting cars spinning. */
    g=car();g.action=14;mover_apply_action(&g);assert(g.unit_state==13);
    for(int mode=0;mode<=10;mode++)for(int kind=0;kind<=32;kind++) {
        g=(Gang){.mode=mode,.kind=kind};
        int legacy=!gang_source_member(&g) && mode!=1 && mode!=2 && mode!=7 && mode!=8 && mode!=4 && mode!=9 && mode!=6 && mode!=5;
        assert(gang_render_resets_motion(&g)==(legacy && !(mode==3 && kind==11)));
    }
}
static unsigned char *readfile(const char *path)
{
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));
    long n=ftell(f);assert(n>0);rewind(f);unsigned char *p=malloc(n);assert(p);
    assert(fread(p,1,n,f)==(size_t)n);fclose(f);return p;
}
static void real_poses(void)
{
    const JgcChar *ch=bank.chars+car_model;assert(ch->nbones==8);
    for(int action=1;action<=8;action++) {
        Gang g=car();g.action=action;mover_apply_action(&g);g.action=0;g.state=0;
        int motion=patcar_motion(g.unit_state,binding);
        CharPose expected[8],actual[8],wrapped[8];CharSampleCursor cursor;
        float end=patcar_turn_end(action);
        chars_sample_prepare(&bank,ch,ch->motion0+motion,end,&cursor);
        for(unsigned bone=0;bone<8;bone++)chars_sample_prepared(&cursor,bone,expected+bone);
        for(int tick=0;tick<180;tick++) {
            mover_tick(&g,(float[3]){0},0,NULL,NULL);
            if(g.m[0].frame<end)continue;
            chars_sample_prepare(&bank,ch,ch->motion0+motion,displayed(&g),&cursor);
            for(unsigned bone=0;bone<8;bone++)chars_sample_prepared(&cursor,bone,actual+bone);
            assert(!memcmp(expected,actual,sizeof expected));checked++;
        }
        /* Reproduce the original wrap with the same production sampler and
           actual assets: its 22nd tick jumps to the neutral start pose. */
        unsigned n=bank.motions[ch->motion0+motion].nframes;assert(end<n);
        chars_sample_prepare(&bank,ch,ch->motion0+motion,(float)n,&cursor);
        for(unsigned bone=0;bone<8;bone++)chars_sample_prepared(&cursor,bone,wrapped+bone);
        assert(memcmp(expected,wrapped,sizeof expected));
    }
    for(int state=2;state<=12;state++) {
        Gang g=car();g.unit_state=state;g.m[0].frame=10000;
        unsigned n=bank.motions[ch->motion0+patcar_motion(state,binding)].nframes;
        assert(displayed(&g)==(float)(n-1));
    }
}
int main(int argc,char **argv)
{
    JgcHeader header={.n_chars=1};JgcChar model={.nmotions=16};JgcMotion motions[16];
    for(int i=0;i<16;i++){binding[i]=i;motions[i]=(JgcMotion){40,0};}
    bank=(Chars){.h=&header,.chars=&model,.motions=motions};turns();
    if(argc==3) {
        unsigned char *data=readfile(argv[1]),*maps=readfile(argv[2]);
        bank=(Chars){.base=data,.h=(JgcHeader *)data};
        bank.chars=(JgcChar *)(data+bank.h->off_chars);bank.bones=(JgcBone *)(data+bank.h->off_bones);
        bank.motions=(JgcMotion *)(data+bank.h->off_motions);
        car_model=26;assert(!strcmp(bank.chars[car_model].name,"PatCar"));memcpy(binding,maps+176,16);
        turns();real_poses();free(maps);free(data);
    }
    printf("PatCar checks passed: %u controller / pose samples\n",checked);return 0;
}
