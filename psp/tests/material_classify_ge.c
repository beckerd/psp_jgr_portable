/* PSP VFPU and delayed GE execution of both exact material clip streams. */
#include <pspkernel.h>
#include <pspgu.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "diagnostics.h"
#include "skyclip.h"
PSP_MODULE_INFO("Material clip GE check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
typedef JgsVert DrawVert;
#define VFMT (GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_INDEX_16BIT|GU_TRANSFORM_3D)
static unsigned list[65536] __attribute__((aligned(64)));
static unsigned call[65536] __attribute__((aligned(64)));
static unsigned short pixels_ref[480*272];
static unsigned char clip_codes[4096];
static unsigned stream_hash,stream_calls;
static DrawVert *publish_vertices(const void *src,unsigned count)
{DrawVert *v=sceGuGetMemory(count*sizeof *v);memcpy(v,src,count*sizeof *v);return v;}
static void ge_submit_draw(int primitive,int format,unsigned count,const void *indices,const void *vertices)
{
    const unsigned char *v=vertices;stream_calls++;
    stream_hash=(stream_hash^count)*16777619u;
    for(unsigned i=0;i<count*sizeof(DrawVert);i++)stream_hash=(stream_hash^v[i])*16777619u;
    sceGuDrawArray(primitive,format,count,indices,vertices);
}
#include "material_clip_reference.inc"
#include "char_material_clip.inc"
static unsigned seed=0x781821u;
static float random_float(void)
{seed=seed*1664525u+1013904223u;return (float)(seed>>8)/16777216.f;}
int main(void)
{
    FILE *out=fopen("material-clip-ge-result.txt","wb");if(!out)return 1;
    fputs("START\n",out);fflush(out);
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);
    sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);sceGuDisable(GU_CULL_FACE);sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);
    const ScePspFMatrix4 identity={{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}};
    sceGuSetMatrix(GU_PROJECTION,&identity);sceGuSetMatrix(GU_VIEW,&identity);sceGuSetMatrix(GU_MODEL,&identity);
    sceGuClearColor(0xff000000);sceGuFinish();sceGuSync(0,0);
    unsigned errors=0,frames=0,nonempty_pairs=0;material_classify_enabled=1;
    for(unsigned view=0;view<48;view++) {
        DrawVert vertices[37];unsigned short indices[300];
        float planes[6][4]={{1,0,0,.9f},{-1,0,0,.9f},{0,1,0,.9f},{0,-1,0,.9f},{0,0,1,.9f},{0,0,-1,.9f}};
        for(unsigned k=0;k<37;k++)vertices[k]=(DrawVert){.u=random_float(),.v=random_float(),.color=(seed&0xffffffu)|0x80000000u,
            .x=(random_float()-.5f)*2.5f,.y=(random_float()-.5f)*2.5f,.z=(random_float()-.5f)*2.5f};
        for(unsigned k=0;k<300;k++)indices[k]=(unsigned short)(random_float()*37);
        if(view%4==0)for(unsigned p=0;p<6;p++)planes[p][(p/2+1)%3]=.17f;
        if(view%5==0)for(unsigned k=0;k<37;k++)vertices[k].x=k%2 ? .9f:-.9f;
        if(view%7==0)vertices[0].z=NAN;
        unsigned mask=view%3 ? 63u:1u<<(view%6),expected_hash=0,expected_calls=0,expected_tris=0;
        for(unsigned mode=0;mode<2;mode++) {
            stream_hash=2166136261u;stream_calls=0;
            sceGuStart(GU_CALL,call);
            unsigned tris=mode ? draw_classified_material(vertices,indices,300,37,planes,mask):draw_clipped_material(vertices,indices,300,planes,mask);
            sceGuFinish();
            if(!mode){expected_hash=stream_hash;expected_calls=stream_calls;expected_tris=tris;}
            unsigned mismatch=stream_hash!=expected_hash || stream_calls!=expected_calls || tris!=expected_tris;
            sceKernelDcacheWritebackAll();sceGuStart(GU_DIRECT,list);sceGuClear(GU_COLOR_BUFFER_BIT);
            sceGuCallList(call);sceGuFinish();sceGuSync(0,0);
            const volatile unsigned short *pixels=(void *)0x44000000;unsigned different=0,nonempty=0;
            for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++) {
                unsigned short p=pixels[y*512+x];nonempty+=p!=0;
                if(!mode)pixels_ref[y*480+x]=p;else different+=p!=pixels_ref[y*480+x];
            }
            if(mode && nonempty)nonempty_pairs++;
            if(different || mismatch)errors++;frames++;
            fprintf(out,"FRAME view=%u mode=%u different=%u stream_mismatch=%u nonempty=%u\n",view,mode,different,mismatch,nonempty);fflush(out);
        }
    }
    fprintf(out,"END frames=%u nonempty_pairs=%u errors=%u triangles=%u bypassed=%u\n",frames,nonempty_pairs,errors,material_classify_work[1],material_classify_work[3]+material_classify_work[4]);
    fclose(out);sceGuTerm();sceKernelExitGame();return errors!=0;
}
