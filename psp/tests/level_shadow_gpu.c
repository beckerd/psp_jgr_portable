/* Standalone PSP test: synthetic volumes only, no game assets. */
#include <pspkernel.h>
#include <pspgu.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <string.h>
#include "level_shadow_draw.h"
#include "level_shadow_draw.c"
#include "shadow_frame_packet.c"
PSP_MODULE_INFO("Shadow probe",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER);
static unsigned list[512*1024] __attribute__((aligned(64)));
#ifdef SHADOW_PROBE_IMAGES
static unsigned char picture[480*272*3];
#endif
static const float identity4[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static const uint16_t indices[36]={0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,3,7,6,3,6,2,0,4,7,0,7,3,1,2,6,1,6,5};
void ge_submit_aux(int primitive,int format,int count,const void *ix,const void *v){sceGuDrawArray(primitive,format,count,ix,v);}
static ShadowPacketBuilder builder;
static ShadowFramePackets output;
static unsigned city_group,actor_group;
static void capture_test_mesh(void *actor,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    unsigned group=actor?SHADOW_CITY_MAX_PLACEMENTS+actor_group:city_group++;
    shadow_packet_source(&builder,&output,actor!=NULL,group,0,v,nv,ix,ni);
    while(builder.count && !output.overflow)shadow_packet_step(&builder,&output);
}
static void box(float left,float right,float bottom,float top,float near,float far,void *player)
{
    float v[8][3]={{left,bottom,far},{right,bottom,far},{right,top,far},{left,top,far},
        {left,bottom,near},{right,bottom,near},{right,top,near},{left,top,near}};
    capture_test_mesh(player,v,8,indices,36);
}
static void mixed_boxes(unsigned mode)
{
    float v[256][3];uint16_t ix[1152];
    for(unsigned j=0;j<32;j++) {
        float near=j==31&&mode==1?.5f:-4,far=j==31?-20:-8,edge=j==31&&mode==2?1000:2;
        float cube[8][3]={{-edge,-edge,far},{edge,-edge,far},{edge,edge,far},{-edge,edge,far},
            {-edge,-edge,near},{edge,-edge,near},{edge,edge,near},{-edge,edge,near}};
        memcpy(v+j*8,cube,sizeof cube);for(unsigned k=0;k<36;k++)ix[j*36+k]=indices[k]+j*8;
    }
    capture_test_mesh(NULL,v,256,ix,1152);
}
static void surface(float x0,float x1)
{
    float (*v)[3]=sceGuGetMemory(24);
    v[0][0]=x0;v[0][1]=0;v[0][2]=65535.f*(1.f-(-11.f/9.f*-6-20.f/9.f)/6)*.5f;
    v[1][0]=x1;v[1][1]=272;v[1][2]=v[0][2];
    sceGuColor(0xffc8c8c8);sceGuDisable(GU_CULL_FACE);sceGuDisable(GU_BLEND);
    sceGuDrawArray(GU_SPRITES,GU_VERTEX_32BITF|GU_TRANSFORM_2D,2,NULL,v);
}
int main(void)
{
    sceGuInit();unsigned failures=0,total=0;
    FILE *progress=fopen("shadow-progress.txt","w");
    float projection[16]={1,0,0,0,0,1,0,0,0,0,-11.f/9.f,-20.f/9.f,0,0,-1,0};
    for(unsigned test=0;test<17;test++) {
        if(progress){fprintf(progress,"case %u begin\n",test);fflush(progress);}
        sceGuStart(GU_DIRECT,list);
        sceGuDrawBuffer(GU_PSM_8888,0,512);sceGuDepthBuffer((void *)(512*272*4),512);
        sceGuDispBuffer(480,272,0,512);sceGuOffset(2048-240,2048-136);sceGuViewport(2048,2048,480,272);
        sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);sceGuDepthRange(65535,0);
        sceGuEnable(GU_DEPTH_TEST);sceGuDepthFunc(GU_GEQUAL);sceGuDepthMask(GU_FALSE);
        sceGuEnable(GU_CLIP_PLANES);
        sceGuDisable(GU_TEXTURE_2D);sceGuDisable(GU_ALPHA_TEST);sceGuDisable(GU_STENCIL_TEST);sceGuPixelMask(0);
        sceGuClearColor(0xffc8c8c8);sceGuClearDepth(0);sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT|GU_STENCIL_BUFFER_BIT);
        ScePspFMatrix4 matrix;float *m=(float *)&matrix;
        for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)m[c*4+r]=projection[r*4+c];
        sceGuSetMatrix(GU_PROJECTION,&matrix);
        surface(0,480);level_shadow_draw_frame(identity4);
        city_group=actor_group=0;shadow_packet_begin(&builder,&output,projection);
        if(test>=11) {
            if(test==14)box(-2,0,-2,2,-4,-8,NULL);
            if(test==15)for(unsigned j=0;j<256;j++)box(-2,2,-2,2,-4,-8,NULL);
            for(unsigned actor=0;actor<(test==16?2u:1u);actor++) {
                actor_group=actor;
                for(unsigned j=0;j<10;j++)box(test==14?0:-2,2,-2,2,test==13?.5f:-4,test==12?-20:-8,(void *)1);
            }
        }
        else if(test>=8)mixed_boxes(test-8);
        else if(test==1){box(-2,1,-2,2,-4,-8,0);box(-1,2,-2,2,-4,-8,(void *)1);}
        else if(test==2)box(-2,2,-2,2,.5f,-8,0);
        else if(test==3)box(-2,2,-2,2,-4,-20,0);
        else if(test==4)box(-20,20,-20,20,.5f,-20,0);
        else if(test==5){box(-2,0,-2,2,-4,-8,0);box(0,2,-2,2,-4,-8,(void *)1);}
        else if(test==6){box(-2,2,-2,2,-4,-20,0);box(-2,2,-2,2,-4,-8,0);}
        else box(-2,2,-2,2,-4,-8,0);
        if(output.overflow)failures++;
        else level_shadow_draw_import(&output);
        if(progress){fprintf(progress,"packets=%u first_indices=%u far=%g\n",packet_count,packet_count?packets[0].count:0,builder.clip.far_center[2]);fflush(progress);}
        level_shadow_draw_world();
        if(test==5||test==14){level_shadow_draw_receivers_begin();level_shadow_draw_receiver(1);surface(220,360);level_shadow_draw_receiver(0);level_shadow_draw_receivers_end();}
        if(test==11&&work.draws>=21)failures++; /* batching must save actual GE calls */
        if(test==7){unsigned before=work.draws;level_shadow_draw_receivers_begin();level_shadow_draw_receiver(0);level_shadow_draw_receivers_end();if(work.draws!=before||work.actor_skips!=1)failures++;}
        sceGuFinish();sceKernelDcacheWritebackAll();sceGuSync(0,0);
        if(progress){fprintf(progress,"case %u rendered\n",test);fflush(progress);}
        const uint32_t *pixels=(const void *)((uintptr_t)sceGeEdramGetAddr()|0x40000000u);
        if(progress){fprintf(progress,"center=%08x\n",(unsigned)pixels[136*512+240]);fflush(progress);}
        for(unsigned y=4;y<268;y+=7)for(unsigned x=4;x<476;x+=7) {
            float px=((x+.5f)/480*2-1)*6,py=(1-(y+.5f)/272*2)*6;
            if(fabsf(fabsf(px)-2)<.1f||fabsf(fabsf(py)-2)<.1f||((test==5||test==14)&&fabsf(px)<.1f))continue;
            int inside=test==4||test==10||(fabsf(px)<2&&fabsf(py)<2);
            if((test==5||test==14)&&x>=220&&x<360)inside=px<0&&fabsf(py)<2;
            unsigned expected=inside?100:200,actual=pixels[y*512+x]&255;
            total++;if(actual+1<expected||actual>expected+1)failures++;
        }
#ifdef SHADOW_PROBE_IMAGES
        char path[32];snprintf(path,sizeof path,"shadow-%u.ppm",test);FILE *f=fopen(path,"wb");
        if(f){fprintf(f,"P6\n480 272\n255\n");for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++){uint32_t p=pixels[y*512+x];unsigned at=(y*480+x)*3;picture[at]=p;picture[at+1]=p>>8;picture[at+2]=p>>16;}fwrite(picture,1,sizeof picture,f);fclose(f);}
#endif
    }
    FILE *f=fopen("shadow-result.json","w");if(f){fprintf(f,"{\"samples\":%u,\"failed\":%u,\"cases\":17}\n",total,failures);fclose(f);}
    if(progress)fclose(progress);
    sceGuTerm();sceKernelExitGame();return failures?1:0;
}
