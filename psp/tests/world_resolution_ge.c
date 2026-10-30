/* Execute the production resolve on the GE. Test both swapped buffers,
   edge padding, fresh depth, native HUD, and a production city replay.
   Emulator timings are deliberately not used as performance evidence. */
#include <pspkernel.h>
#include <pspgu.h>
#include <pspge.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include "gfx.h"
#include "gfx_buffer.h"
#include "stage.h"
PSP_MODULE_INFO("World resolution check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
#define BUF_WIDTH 512
#define ge_submit_aux sceGuDrawArray
static unsigned list[65536] __attribute__((aligned(64)));
static void *draw_buffer;
void gfx_mode2d(void)
{sceGuDisable(GU_DEPTH_TEST);sceGuDepthMask(GU_TRUE);sceGuDisable(GU_CULL_FACE);sceGuEnable(GU_BLEND);sceGuDisable(GU_TEXTURE_2D);}
void gfx_mode3d(void)
{sceGuEnable(GU_DEPTH_TEST);sceGuDepthMask(GU_FALSE);sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CW);sceGuDisable(GU_BLEND);sceGuDisable(GU_TEXTURE_2D);}
#include "world_resolution.inc"
static void *read_file(const char *path)
{
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    fseek(f,0,SEEK_END);unsigned n=ftell(f);rewind(f);void *p=memalign(64,(n+63)&~63u);
    if(!p || fread(p,1,n,f)!=n){free(p);p=NULL;}fclose(f);return p;
}
static void identity(ScePspFMatrix4 *m)
{memset(m,0,sizeof *m);float *p=(void *)m;p[0]=p[5]=p[10]=p[15]=1;}
static void quad(float x0,float y0,float x1,float y1,float z,unsigned color)
{
    typedef struct {unsigned c;float x,y,z;} V;
    V *v=sceGuGetMemory(4*sizeof *v);
    v[0]=(V){color,x0,y0,z};v[1]=(V){color,x1,y0,z};v[2]=(V){color,x0,y1,z};v[3]=(V){color,x1,y1,z};
    sceGuDrawArray(GU_TRIANGLE_STRIP,GU_COLOR_8888|GU_VERTEX_32BITF,4,NULL,v);
}
static void hud(void)
{
    sceGuDisable(GU_DITHER); /* compare exact colours, independent of dithering */
    /* A model in the HUD uses native viewport/depth after the world copy. */
    ScePspFMatrix4 id;identity(&id);
    sceGuSetMatrix(GU_PROJECTION,&id);sceGuSetMatrix(GU_VIEW,&id);sceGuSetMatrix(GU_MODEL,&id);
    sceGuClear(GU_DEPTH_BUFFER_BIT);gfx_mode3d();sceGuDisable(GU_CULL_FACE);
    quad(-.1f,-.1f,.1f,.1f,.75f,0xffffffff);
    typedef struct {unsigned c;short x,y,z;} V;
    V *v=sceGuGetMemory(4*sizeof *v);
    v[0]=(V){0xffffffff,479,0,0};v[1]=(V){0xffffffff,480,272,0};
    v[2]=(V){0xffffffff,0,271,0};v[3]=(V){0xffffffff,480,272,0};
    gfx_mode2d();sceGuDisable(GU_BLEND);
    sceGuDrawArray(GU_SPRITES,GU_COLOR_8888|GU_VERTEX_16BIT|GU_TRANSFORM_2D,4,NULL,v);
}
static void start(unsigned buffer,unsigned q)
{
    draw_buffer=(void *)(uintptr_t)buffer;
    sceKernelDcacheWritebackAll();sceGuStart(GU_DIRECT,list);
    sceGuDrawBufferList(GU_PSM_5650,draw_buffer,512);
    gfx_world_resolution(q);gfx_world_begin(1);gfx_mode3d();
    sceGuDisable(GU_CULL_FACE);sceGuDisable(GU_DITHER);sceGuDisable(GU_ALPHA_TEST);
    sceGuDepthOffset(0);sceGuClearColor(0xff00ff00);sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);
}
static const volatile unsigned short *complete(void)
{sceKernelDcacheWritebackAll();sceGuFinish();sceGuSync(0,0);return (void *)(0x44000000u+(uintptr_t)draw_buffer);}
static void save_pixels(const char *path,const volatile unsigned short *fb)
{FILE *f=fopen(path,"wb");if(f){for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++){unsigned short p=fb[y*512+x];fwrite(&p,2,1,f);}fclose(f);}}
int main(void)
{
    FILE *result=fopen("resolution-ge-result.txt","wb");if(!result)return 2;
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);
    sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuEnable(GU_SCISSOR_TEST);sceGuDepthRange(65535,0);sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_CLIP_PLANES);sceGuShadeModel(GU_SMOOTH);
    sceGuDisable(GU_LIGHTING);sceGuFinish();sceGuSync(0,0);
    unsigned errors=0;
    for(unsigned iteration=0;iteration<2;iteration++)for(unsigned buffer=0;buffer<=0x44000;buffer+=0x44000)
    for(unsigned q=2;q<=4;q++) {
        /* Poison unused memory before each frame. Its bytes must not leak
           into linear filtering or be overwritten outside buffer ownership. */
        volatile unsigned short *ram=(void *)0x44000000;
        for(unsigned i=0;i<2*1024*1024/2;i++)ram[i]=0x51aa;
        start(buffer,q);
        ScePspFMatrix4 id;identity(&id);sceGuSetMatrix(GU_PROJECTION,&id);sceGuSetMatrix(GU_VIEW,&id);sceGuSetMatrix(GU_MODEL,&id);
        /* Front red must occlude later blue; the untouched edges stay green. */
        quad(-.75f,-.75f,.75f,.75f,-.5f,0xff0000ff);
        quad(-.75f,-.75f,.75f,.75f,.5f,0xffff0000);
        gfx_world_resolve();gfx_world_resolve(); /* idempotent boundary */
        unsigned dims[2];gfx_world_dimensions(dims);
        hud();const volatile unsigned short *fb=complete();unsigned bad=0;
        for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++) {
            unsigned expected=0x07e0;
            if(x==479 || y==271)expected=0xffff;
            else if(x>218 && x<261 && y>124 && y<147)expected=0xffff;
            else if(x>212 && x<267 && y>119 && y<152)continue;
            else if(x>65 && x<414 && y>39 && y<232)expected=0x001f;
            else if(x>54 && x<425 && y>28 && y<243)continue;
            if(fb[y*512+x]!=expected)bad++;
        }
        unsigned other=buffer ? 0:0x44000/2;
        for(unsigned i=0;i<512*272;i++)bad+=ram[other+i]!=0x51aa;
        for(unsigned i=0xcc000/2;i<2*1024*1024/2;i++)bad+=ram[i]!=0x51aa;
        bad+=dims[0]!=480*q/4 || dims[1]!=272*q/4;
        fprintf(result,"synthetic iteration=%u buffer=%u quarters=%u errors=%u\n",iteration,buffer,q,bad);fflush(result);errors+=bad;
        if(bad){char path[80];snprintf(path,sizeof path,"failed-%u-%u-%u.rgb565",iteration,buffer,q);save_pixels(path,fb);}
    }
    unsigned char *bank=read_file("stage1.jgs");if(!bank){fprintf(result,"bank missing\n");fclose(result);return 3;}
    const JgsHeader *h=(void *)bank;const JgsTex *tex=(void *)(bank+h->off_tex);
    for(unsigned view=0;view<16;view++)for(unsigned q=2;q<=4;q++) {
        char path[80];snprintf(path,sizeof path,"city-%u-2.bin",view);unsigned char *data=read_file(path);if(!data)return 4;
        start((view&1)*0x44000,q);
        ScePspFMatrix4 projection,id;float *m=(void *)&projection;const float *clip=(void *)data;
        for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++)m[i*4+j]=clip[j*4+i];
        identity(&id);
        sceGuSetMatrix(GU_PROJECTION,&projection);sceGuSetMatrix(GU_VIEW,&id);sceGuSetMatrix(GU_MODEL,&id);
        sceGuClutMode(GU_PSM_8888,0,255,0);sceGuTexMode(GU_PSM_T8,0,0,1);sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
        sceGuTexFilter(GU_LINEAR,GU_LINEAR);sceGuTexWrap(GU_REPEAT,GU_REPEAT);sceGuTexScale(1,1);sceGuTexOffset(0,0);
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
        gfx_world_resolve();hud();const volatile unsigned short *fb=complete();
        snprintf(path,sizeof path,"resolution-%u-%u.rgb565",view,q);save_pixels(path,fb);
        fprintf(result,"city view=%u quarters=%u draws=%u triangles=%u\n",view,q,draws,triangles);fflush(result);free(data);
    }
    fprintf(result,"END errors=%u synthetic=12 city=48\n",errors);fclose(result);free(bank);sceGuTerm();sceKernelExitGame();return errors ? 1:0;
}
