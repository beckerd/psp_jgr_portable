/* Replay real city clipping output through the production chain compiler.
   SDK draws, cold chains and retained chains must produce identical pixels.
   Emulator timings are not used as PSP performance evidence. */
#include <pspkernel.h>
#include <pspgu.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include "diagnostics.h"
#include "stage.h"
PSP_MODULE_INFO("City chain GE check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
#define STAGE_DRAW_ENTRIES 1024
#define STAGE_DRAW_INSTANCE 1
#define STAGE_DRAW_OBJECT 2
#define STAGE_COMMAND_PREFIX_WORDS 13u
#define STAGE_COMMAND_WORDS 20u
#define STAGE_TEXTURE_CACHE_SLOTS 512
#define CITY_SCOPE(s,kind) ((void)0)
typedef struct {unsigned short index;unsigned char mask,flags;} StageDrawEntry;
static struct {StageDrawEntry draw[STAGE_DRAW_ENTRIES];unsigned draw_count[2];} stage_prepared;
static unsigned command_packets[1024][20] __attribute__((aligned(64)));
static const Stage *command_owner,*texture_owner,*palette_owner;
static const unsigned char *texture_pixels[512];
static unsigned command_count,palette_blocks[512],palette_work[2],texture_hits,texture_misses;
static int command_material_valid=1,command_cache_enabled=2,stage_flat,stage_mipmaps_enabled;
static StageProfile profile;
static int stage_water_texture(const Stage *s,unsigned tex){return 0;}
static int stage_mip_slot(const Stage *s,unsigned tex){return 0;}
static int city_plan_active(const Stage *s,const float planes[6][4]){return 1;}
static unsigned stage_palette_count(const Stage *s,unsigned tex){return palette_blocks[tex];}
static void ge_submit_city_chain(const void *p,unsigned batches){sceGuCallList(p);}
#include "stage_city_sampler.inc"
#include "stage_command_chain.inc"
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
static void other_state(const unsigned *s)
{
    if(s[3])sceGuEnable(GU_BLEND);else sceGuDisable(GU_BLEND);
    if(s[4])sceGuEnable(GU_ALPHA_TEST);else sceGuDisable(GU_ALPHA_TEST);
    sceGuDepthMask(s[5]);sceGuFrontFace(s[6]);sceGuBlendFunc(s[7],s[8],s[9],s[10],s[11]);
    sceGuDepthOffset(s[12]);sceGuAlphaFunc(s[13],s[14],s[15]);
}
int main(void)
{
    FILE *out=fopen("chain-ge-result.txt","wb");if(!out)return 2;
    unsigned char *bank=read_file("stage1.jgs");if(!bank)return 3;
    Stage stage={.base=bank,.h=(void *)bank};stage.tex=(void *)(bank+stage.h->off_tex);
    JgsBatch batches[1024];stage.batch=batches;
    const unsigned *states[1024];const void *vertices[1024];unsigned short *indices[1024];
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);
    sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthRange(65535,0);sceGuDepthFunc(GU_GEQUAL);sceGuEnable(GU_DEPTH_TEST);sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);sceGuDisable(GU_LIGHTING);sceGuClutMode(GU_PSM_8888,0,255,0);
    sceGuTexMode(GU_PSM_T8,0,0,1);sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR,GU_LINEAR);sceGuTexWrap(GU_REPEAT,GU_REPEAT);sceGuTexScale(1,1);sceGuTexOffset(0,0);
    sceGuClearColor(0xff808080);sceGuClearDepth(0);sceGuFinish();sceGuSync(0,0);
    unsigned errors=0,frames=0;
    for(unsigned view=0;view<16;view++) {
        char path[80];snprintf(path,sizeof path,"city-%u-2.bin",view);unsigned char *data=read_file(path);if(!data)return 4;
        unsigned char *cursor=data+64;unsigned count=0;
        while(*(unsigned *)cursor) {
            if(count==1024)return 5;
            const unsigned *s=(void *)cursor;cursor+=72;states[count]=s;vertices[count]=cursor;cursor+=s[0]*24;
            if(s[0]>65535 || s[16]>=512)return 6;
            indices[count]=memalign(64,(s[0]*2+63)&~63u);if(!indices[count])return 7;
            for(unsigned k=0;k<s[0];k++)indices[count][k]=k;
            batches[count]=(JgsBatch){.n_idx=s[0],.n_vert=s[0],.tex=s[16],.flags=s[1]?0:JGS_B_NOTEX};
            stage_prepared.draw[count]=(StageDrawEntry){count,!!(s[2]||s[3]||s[4]||s[5]||s[12]),STAGE_DRAW_OBJECT};
            palette_blocks[s[16]]=s[17];
            unsigned *packet=(void *)((uintptr_t)command_packets[count]|0x40000000u);
            memset(packet,0,20*4);sceGuStart(GU_CALL,packet);sceGuDisable(GU_CULL_FACE);
            if(s[1]) {const JgsTex *t=stage.tex+s[16];sceGuEnable(GU_TEXTURE_2D);
                sceGuClutLoad(s[17],bank+t->off_clut);sceGuTexImage(0,t->w,t->h,t->w,bank+t->off_pix);
            }else sceGuDisable(GU_TEXTURE_2D);
            if(sceGuFinish()>56)return 8;
            for(unsigned k=0;k<13;k++)if(packet[k]>>24==0x0b)packet[k]=0;
            uintptr_t idx=(uintptr_t)indices[count],v=(uintptr_t)vertices[count];unsigned *p=packet+13;
            p[0]=0x12000000u|GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_INDEX_16BIT;
            p[1]=0x10000000u|((idx>>8)&0xf0000);p[2]=0x02000000u|(idx&0xffffff);
            p[3]=0x10000000u|((v>>8)&0xf0000);p[4]=0x01000000u|(v&0xffffff);
            p[5]=0x04000000u|(GU_TRIANGLES<<16)|s[0];p[6]=0x0b000000u;count++;
        }
        sceKernelDcacheInvalidateRange(command_packets,sizeof command_packets);
        command_owner=palette_owner=&stage;command_count=count;stage_prepared.draw_count[0]=count;
        ScePspFMatrix4 projection,id;float *m=(void *)&projection;const float *clip=(void *)data;
        for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++)m[i*4+j]=clip[j*4+i];identity(&id);
        for(unsigned buffer=0;buffer<=0x44000;buffer+=0x44000)for(unsigned mode=0;mode<3;mode++) {
            stage_chain_frame_begin();stage_chain_mode(mode!=0);if(mode==1)stage_chain_forget();
            const StageChainCache *chain=stage_chain_prepare(&stage,0,0,NULL);
            sceKernelDcacheWritebackAll();sceGuStart(GU_DIRECT,list);sceGuDrawBufferList(GU_PSM_5650,(void *)(uintptr_t)buffer,512);
            sceGuDepthMask(GU_FALSE);sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);
            sceGuSetMatrix(GU_PROJECTION,&projection);sceGuSetMatrix(GU_VIEW,&id);sceGuSetMatrix(GU_MODEL,&id);
            unsigned at=0,run=0;int texture=-1,two=-1;
            while(at<count) {
                const unsigned *s=states[at];other_state(s);
                unsigned covered=stage_chain_draw(&stage,chain,&run,at,&texture,&two);
                if(covered){at+=covered;continue;}
                if(s[1]) {const JgsTex *t=stage.tex+s[16];sceGuEnable(GU_TEXTURE_2D);
                    sceGuClutLoad(s[17],bank+t->off_clut);sceGuTexImage(0,t->w,t->h,t->w,bank+t->off_pix);
                }else sceGuDisable(GU_TEXTURE_2D);
                if(s[2])sceGuEnable(GU_CULL_FACE);else sceGuDisable(GU_CULL_FACE);
                sceGuDrawArray(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF,s[0],NULL,vertices[at]);
                texture=s[1]?(int)s[16]:-2;two=!s[2];at++;
            }
            sceGuFinish();sceGuSync(0,0);const volatile unsigned short *fb=(void *)(0x44000000u+buffer);
            unsigned different=0,nonempty=0;
            for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++) {
                unsigned short pixel=fb[y*512+x];nonempty+=pixel!=0x8410;
                if(!mode)reference[y*480+x]=pixel;else different+=pixel!=reference[y*480+x];
            }
            errors+=different!=0 || !nonempty;frames++;
            fprintf(out,"view=%u buffer=%u mode=%u nonempty=%u different=%u\n",view,buffer,mode,nonempty,different);fflush(out);
        }
        for(unsigned k=0;k<count;k++)free(indices[k]);free(data);stage_chain_forget();
    }
    errors+=!city_chain_work[1] || !city_chain_work[3];
    fprintf(out,"END frames=%u errors=%u chains=%u batches=%u hits=%u\n",frames,errors,city_chain_work[3],city_chain_work[4],city_chain_work[1]);
    fclose(out);free(bank);sceGuTerm();sceKernelExitGame();return errors!=0;
}
