#include <pspkernel.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspge.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <math.h>
#include "charanim.h"
#include "char_strip.h"
PSP_MODULE_INFO("Ordered mesh GE check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
static unsigned list[8192] __attribute__((aligned(64)));
static unsigned char vertices[1024*32] __attribute__((aligned(64)));
static unsigned short strip[1024] __attribute__((aligned(64)));
static unsigned short reference[480*272];
static unsigned short map[1024],joined[1024];
static void identity(ScePspFMatrix4 *m){memset(m,0,sizeof *m);float *p=(void *)m;p[0]=p[5]=p[10]=p[15]=1;}
static unsigned hash(void){const volatile unsigned short *p=(void *)0x44000000;unsigned h=2166136261u;for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++)h=(h^p[y*512+x])*16777619u;return h;}
int main(void)
{
 FILE *f=fopen("chars.jgc","rb");if(!f)return 1;fseek(f,0,SEEK_END);unsigned size=ftell(f);rewind(f);
 unsigned char *data=memalign(64,size);if(!data || fread(data,1,size,f)!=size)return 2;fclose(f);
 const JgcHeader *h=(const void *)data;const JgcBatch *batch=(const void *)(data+h->off_batches);const JgcTex *tex=(const void *)(data+h->off_tex);
 sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
 sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
 sceGuDepthRange(65535,0);sceGuDepthFunc(GU_GEQUAL);sceGuEnable(GU_DEPTH_TEST);sceGuEnable(GU_CLIP_PLANES);sceGuShadeModel(GU_SMOOTH);sceGuDisable(GU_LIGHTING);
 sceGuClutMode(GU_PSM_8888,0,255,0);sceGuTexMode(GU_PSM_T8,0,0,1);sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexFilter(GU_LINEAR,GU_LINEAR);sceGuTexWrap(GU_REPEAT,GU_REPEAT);
 sceGuClearColor(0xff233455);sceGuClearDepth(0);sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);sceGuFinish();sceGuSync(0,0);unsigned empty=hash();
 unsigned cases=0,errors=0,nonempty=0,totaldiff=0,chosen=0,max_channel=0;FILE *trace=fopen("mesh-ge-differences.txt","wb");
 for(unsigned b=0;b<h->n_batches && chosen<32;b+=7) {
  const JgcBatch *v=batch+b;if(v->n_idx<6 || v->n_idx>1024 || v->n_vert>256)continue;
  const unsigned char *src=data+h->off_verts+v->vert_off*28;const unsigned short *idx=(const void *)(data+h->off_idx+v->idx_off*2);
  unsigned bones[8],nb=0;
  for(unsigned i=0;i<v->n_vert;i++) {
   unsigned bone=*(const unsigned short *)(src+i*28+24),slot=0;while(slot<nb && bones[slot]!=bone)slot++;
   if(slot==nb){if(nb==8){nb=9;break;}bones[nb++]=bone;}
   map[i]=slot;
  }
  if(nb>8)continue;
  unsigned wb=(nb+3)&~3u,stride=wb+24;
  for(unsigned i=0;i<v->n_vert;i++) {unsigned char *out=vertices+i*stride;memset(out,0,wb);out[map[i]]=128;memcpy(out+wb,src+i*28,24);}
  for(unsigned i=0;i<v->n_vert;i++){map[i]=i;for(unsigned j=0;j<i;j++)if(!memcmp(vertices+i*stride,vertices+j*stride,stride)){map[i]=map[j];break;}}
  for(unsigned i=0;i<v->n_idx;i++)joined[i]=map[idx[i]];
  unsigned ns=char_strip_indices(strip,1024,joined,v->n_idx);if(!ns)continue;chosen++;
  for(unsigned view=0;view<6;view++) {
   unsigned before=0;
   for(unsigned variant=0;variant<2;variant++) {
    sceKernelDcacheWritebackAll();sceGuStart(GU_DIRECT,list);sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);
    sceGumMatrixMode(GU_PROJECTION);sceGumLoadIdentity();sceGumPerspective(60,480.f/272,1,2000);
    sceGumMatrixMode(GU_VIEW);sceGumLoadIdentity();ScePspFVector3 offset={0,-10,view==4 ? -4:view==5 ? -20:-60};sceGumTranslate(&offset);
    sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();sceGumRotateY(view*.67f);sceGumUpdateMatrix();
    for(unsigned i=0;i<nb;i++){ScePspFMatrix4 m;identity(&m);float *p=(void *)&m;p[12]=i*.3f;p[13]=i*.17f;if(view&1)p[0]=-1;sceGuBoneMatrix(i,&m);}
    if(view&2){sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CCW);}else sceGuDisable(GU_CULL_FACE);
    if(view&1){sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);}else sceGuDisable(GU_BLEND);
    if(v->flags&4)sceGuDisable(GU_TEXTURE_2D);else {const JgcTex *t=tex+v->tex;sceGuEnable(GU_TEXTURE_2D);sceGuClutLoad(32,data+t->off_clut);sceGuTexImage(0,t->w,t->h,t->w,data+t->off_pix);}
    sceGuDrawArray(variant ? GU_TRIANGLE_STRIP:GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_INDEX_16BIT|GU_WEIGHT_8BIT|GU_WEIGHTS(nb),variant ? ns:v->n_idx,variant ? strip:idx,vertices);
    sceGuFinish();sceGuSync(0,0);const volatile unsigned short *fb=(void *)0x44000000;
    if(!variant){before=hash();nonempty+=before!=empty;for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++)reference[y*480+x]=fb[y*512+x];}
    else {unsigned diff=0;for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++)if(reference[y*480+x]!=fb[y*512+x]) {
      unsigned a=reference[y*480+x],c=fb[y*512+x];diff++;
      if(trace)fprintf(trace,"batch=%u view=%u xy=%u,%u original=%04x strip=%04x\n",b,view,x,y,a,c);
      for(unsigned k=0;k<3;k++){unsigned shift=k==0?0:k==1?5:11,mask=k==1?63:31;int delta=(int)((a>>shift)&mask)-(int)((c>>shift)&mask);unsigned error=abs(delta);if(error>max_channel)max_channel=error;}
    }if(diff)errors++;totaldiff+=diff;cases++;}
   }
  }
 }
 f=fopen("mesh-ge-result.txt","wb");if(f){fprintf(f,"cases=%u nonempty=%u errors=%u differing_pixels=%u max_565_channel_delta=%u\n",cases,nonempty,errors,totaldiff,max_channel);fclose(f);}
 if(trace)fclose(trace);
 sceGuTerm();sceKernelExitGame();return errors || max_channel>1?1:0;
}
