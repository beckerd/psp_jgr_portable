/* Native GE proof: original T8 and lossless packed storage must produce
   identical framebuffer pixels at all authored mip levels and auto LOD. */
#include <pspkernel.h>
#include <pspgu.h>
#include <pspge.h>
#include <psppower.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <stdint.h>
#include "stage.h"
#include "ge_mip_image.h"
PSP_MODULE_INFO("City texture GE proof",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);
static unsigned commands[16384] __attribute__((aligned(64)));
static unsigned reference[128*128];
static unsigned check_mip_image_words(void)
{
    unsigned errors=0;
    const void *addresses[]={reference,sceGeEdramGetAddr()};
    sceGuStart(GU_CALL,commands);
    for(unsigned i=0;i<2;i++)for(unsigned level=0;level<8;level++) {
        unsigned width=128u>>level,height=width>1 ? width>>1:1;
        unsigned stride=width<16 ? 16:width;
        unsigned *sdk=gu_list->current;
        sceGuTexImage(level,width,height,stride,addresses[i]);
        unsigned *compact=gu_list->current;
        ge_mip_image(level,width,height,stride,addresses[i]);
        errors+=compact-sdk!=4 || gu_list->current-compact!=3 ||
                memcmp(sdk,compact,3*sizeof *sdk)!=0 || sdk[3]!=0xcb000000u;
    }
    sceGuFinish();
    return errors;
}
static unsigned char *read_file(const char *path)
{FILE *f=fopen(path,"rb");if(!f)return NULL;fseek(f,0,SEEK_END);unsigned n=(unsigned)ftell(f);rewind(f);unsigned char *p=memalign(64,(n+63)&~63u);if(!p || fread(p,1,n,f)!=n){free(p);p=NULL;}fclose(f);return p;}
static void draw(const JgsTex *t,const StageTextureLayout *p,const unsigned char *clut,
                 const unsigned char *images[3],unsigned level,int automatic,unsigned extent)
{
    sceGuStart(GU_DIRECT,commands);sceGuClearColor(0x12345678);sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuEnable(GU_TEXTURE_2D);sceGuDisable(GU_DEPTH_TEST);sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_CULL_FACE);sceGuDisable(GU_DITHER);sceGuDisable(GU_LIGHTING);
    sceGuTexMode(p->packed4 ? GU_PSM_T4:GU_PSM_T8,p->levels,0,1);
    sceGuClutMode(GU_PSM_8888,0,0xff,0);sceGuClutLoad(p->palette_bytes/32,clut);
    sceGuTexFunc(GU_TFX_REPLACE,GU_TCC_RGBA);sceGuTexFilter(p->levels ? GU_LINEAR_MIPMAP_NEAREST:GU_LINEAR,GU_LINEAR);
    sceGuTexWrap(GU_REPEAT,GU_REPEAT);sceGuTexLevelMode(automatic ? GU_TEXTURE_AUTO:GU_TEXTURE_CONST,(float)level);
    for(unsigned l=0;l<=p->levels;l++)sceGuTexImage(l,t->w>>l,t->h>>l,stage_texture_stride(t->w>>l,p->packed4),images[l]);
    typedef struct {short u,v,x,y,z;} Vertex;Vertex *v=sceGuGetMemory(2*sizeof *v);
    v[0]=(Vertex){0,0,0,0,0};v[1]=(Vertex){t->w,t->h,(short)extent,(short)extent,0};
    sceGuDrawArray(GU_SPRITES,GU_TEXTURE_16BIT|GU_VERTEX_16BIT|GU_TRANSFORM_2D,2,NULL,v);
    sceGuFinish();sceGuSync(0,0);
}
int main(void)
{
    scePowerSetClockFrequency(333,333,166);sceGuInit();sceGuStart(GU_DIRECT,commands);
    sceGuDrawBuffer(GU_PSM_8888,0,512);sceGuOffset(2048-240,2048-136);sceGuViewport(2048,2048,480,272);
    sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);sceGuFinish();sceGuSync(0,0);
    const unsigned stages[]={1,2,3,5,6};unsigned cases=0,errors=check_mip_image_words(),textures=0;FILE *log=fopen("texture-ge.log","wb");
    for(unsigned bank=0;bank<5;bank++) {
        char path[96];snprintf(path,sizeof path,"assets/stage%u.jgs",stages[bank]);unsigned char *jgs=read_file(path);
        snprintf(path,sizeof path,"assets/stage%u.jgm",stages[bank]);unsigned char *jgm=read_file(path);
        if(!jgs || !jgm){errors++;free(jgs);free(jgm);break;}
        const JgsHeader *h=(const void *)jgs;const JgsTex *tex=(const void *)(jgs+h->off_tex);const unsigned *mh=(const void *)jgm;
        const StageTextureLayout *plans=(const void *)(jgm+32);
        for(unsigned i=0;i<h->n_tex;i++) {
            const JgsTex *t=tex+i;const StageTextureLayout *p=plans+i;const unsigned char *lower=NULL;
            if(p->levels)for(unsigned r=0;r<mh[3];r++) {
                const unsigned char *row=jgm+mh[5]+r*32;unsigned id=row[0]|(unsigned)row[1]<<8;
                if(id==i){unsigned offset;memcpy(&offset,row+12,4);lower=jgm+mh[6]+offset;break;}
            }
            unsigned char *authored=NULL;
            if(lower){unsigned n=(unsigned)t->w*t->h/4+(unsigned)t->w*t->h/16;authored=memalign(64,(n+63)&~63u);if(!authored){errors++;break;}memcpy(authored,lower,n);lower=authored;}
            unsigned bytes=stage_texture_storage(p,t->w,t->h);unsigned char *packed=memalign(64,(bytes+63)&~63u);
            if(!packed || (p->levels && !lower)){errors++;free(packed);break;}
            stage_texture_pack(packed,p,t->w,t->h,jgs+t->off_clut,lower);
            StageTextureLayout original={1024,0,p->levels,0};const unsigned char *a[3]={jgs+t->off_pix,lower,lower ? lower+(unsigned)t->w*t->h/4:NULL};
            for(unsigned vram=0;vram<2;vram++) {
                unsigned char *dest=packed;
                if(vram){dest=(void *)((uintptr_t)sceGeEdramGetAddr()+0x40000000u+512*272*4);volatile unsigned *d=(void *)dest;for(unsigned k=0;k<bytes/4;k++)d[k]=((unsigned *)packed)[k];}
                const unsigned char *b[3];unsigned offset=p->palette_bytes;
                for(unsigned l=0;l<=p->levels;l++){b[l]=dest+offset;offset+=stage_texture_image_bytes(t->w>>l,t->h>>l,p->packed4);}
                sceKernelDcacheWritebackAll();
                for(unsigned mode=0;mode<4;mode++) {
                    unsigned l=mode==3 ? 0:mode;if(l>p->levels)continue;unsigned extent=mode==3 ? 19:113;
                    draw(t,&original,jgs+t->off_clut,a,l,mode==3,extent);
                    volatile unsigned *fb=(void *)((uintptr_t)sceGeEdramGetAddr()+0x40000000u);
                    for(unsigned y=0;y<128;y++)for(unsigned x=0;x<128;x++)reference[y*128+x]=fb[y*512+x];
                    draw(t,p,dest,b,l,mode==3,extent);unsigned mismatch=0;
                    for(unsigned y=0;y<128;y++)for(unsigned x=0;x<128;x++)mismatch+=reference[y*128+x]!=fb[y*512+x];
                    if(mismatch){errors++;fprintf(log,"mismatch stage=%u texture=%u t4=%u level=%u auto=%u vram=%u pixels=%u\n",stages[bank],i,p->packed4,l,mode==3,vram,mismatch);}
                    cases++;
                }
            }
            free(packed);free(authored);textures++;
        }
        fprintf(log,"stage=%u textures=%u cases=%u errors=%u\n",stages[bank],textures,cases,errors);fflush(log);free(jgs);free(jgm);
    }
    fclose(log);FILE *out=fopen("install-result.json","wb");fprintf(out,"{\"status\":%u,\"textures\":%u,\"cases\":%u}\n",errors,textures,cases);fclose(out);sceGuTerm();sceKernelExitGame();return errors!=0;
}
