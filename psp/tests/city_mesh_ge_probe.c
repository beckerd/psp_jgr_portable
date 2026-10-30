/* Replay production-clipper output at native PSP resolution. Frame timing
   here is deliberately irrelevant; this checks the actual GE rasterizer. */
#include <pspkernel.h>
#include <pspgu.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include "stage.h"
PSP_MODULE_INFO("City mesh GE check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
#ifndef CITY_GE_MODES
#define CITY_GE_MODES 2
#endif
static unsigned list[65536] __attribute__((aligned(64)));
static unsigned short reference[480*272];
static void *read_file(const char *path)
{
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    fseek(f,0,SEEK_END);unsigned n=ftell(f);rewind(f);void *p=memalign(64,(n+63)&~63u);
    if(!p || fread(p,1,n,f)!=n){free(p);p=NULL;}fclose(f);return p;
}
static void identity(ScePspFMatrix4 *m)
{memset(m,0,sizeof *m);float *p=(void *)m;p[0]=p[5]=p[10]=p[15]=1;}
int main(void)
{
    FILE *result=fopen("city-ge-result.txt","wb");if(!result)return 2;
    unsigned char *bank=read_file("stage1.jgs");if(!bank){fprintf(result,"bank read failed errno=%d\n",errno);fclose(result);return 1;}
    const JgsHeader *h=(void *)bank;const JgsTex *tex=(void *)(bank+h->off_tex);
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);
    sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthRange(65535,0);sceGuDepthFunc(GU_GEQUAL);sceGuEnable(GU_DEPTH_TEST);sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);sceGuDisable(GU_LIGHTING);sceGuClutMode(GU_PSM_8888,0,255,0);
    sceGuTexMode(GU_PSM_T8,0,0,1);sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR,GU_LINEAR);sceGuTexWrap(GU_REPEAT,GU_REPEAT);sceGuTexScale(1,1);sceGuTexOffset(0,0);
    sceGuClearColor(0xff808080);sceGuClearDepth(0);sceGuFinish();sceGuSync(0,0);
    for(unsigned view=0;view<16;view++)for(unsigned mode=0;mode<CITY_GE_MODES;mode++) {
        char path[80];snprintf(path,sizeof path,"city-%u-%u.bin",view,mode);
        unsigned char *data=read_file(path);if(!data)return 3;
        ScePspFMatrix4 projection,id;float *m=(void *)&projection;const float *clip=(void *)data;
        for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++)m[i*4+j]=clip[j*4+i];identity(&id);
        sceKernelDcacheWritebackAll();sceGuStart(GU_DIRECT,list);sceGuDepthMask(GU_FALSE);
        sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);sceGuSetMatrix(GU_PROJECTION,&projection);
        sceGuSetMatrix(GU_VIEW,&id);sceGuSetMatrix(GU_MODEL,&id);
        unsigned char *cursor=data+64;unsigned draws=0,triangles=0;
        for(;;) {
            const unsigned *s=(void *)cursor;cursor+=18*4;if(!s[0])break;
            static const unsigned states[4]={GU_TEXTURE_2D,GU_CULL_FACE,GU_BLEND,GU_ALPHA_TEST};
            for(unsigned k=0;k<4;k++)if(s[k+1])sceGuEnable(states[k]);else sceGuDisable(states[k]);
            sceGuDepthMask(s[5]);sceGuFrontFace(s[6]);sceGuBlendFunc(s[7],s[8],s[9],s[10],s[11]);
            sceGuDepthOffset(s[12]);sceGuAlphaFunc(s[13],s[14],s[15]);
            if(s[1]){const JgsTex *t=tex+s[16];sceGuClutLoad(s[17],bank+t->off_clut);sceGuTexImage(0,t->w,t->h,t->w,bank+t->off_pix);}
            sceGuDrawArray(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF,s[0],NULL,cursor);
            cursor+=s[0]*24;draws++;triangles+=s[0]/3;
        }
        sceGuFinish();sceGuSync(0,0);const volatile unsigned short *fb=(void *)0x44000000;
        unsigned different=0,large=0,nonempty=0,max_error=0;
        snprintf(path,sizeof path,"city-%u-%u.rgb565",view,mode);FILE *pixels=fopen(path,"wb");
        for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++) {
            unsigned short p=fb[y*512+x],q=reference[y*480+x];if(pixels)fwrite(&p,2,1,pixels);
            if(p!=0x8410)nonempty++;
            if(!mode)reference[y*480+x]=p;
            else if(p!=q){different++;unsigned error=0;
                for(unsigned c=0;c<3;c++){unsigned sh=c==0?0:c==1?5:11,mask=c==1?63:31;unsigned e=abs((int)(p>>sh&mask)-(int)(q>>sh&mask));if(e>error)error=e;}
                large+=error>2;if(error>max_error)max_error=error;
            }
        }
        if(pixels)fclose(pixels);
        fprintf(result,"view=%u mode=%u draws=%u triangles=%u nonempty=%u different=%u large=%u max_channel=%u\n",view,mode,draws,triangles,nonempty,different,large,max_error);fflush(result);
        free(data);
    }
    fclose(result);free(bank);sceGuTerm();sceKernelExitGame();return 0;
}
