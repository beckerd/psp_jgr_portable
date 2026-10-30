/* Delayed GE consumption of the production material cache. Compare retained
   vertices with copied reference draws after cache pressure/invalidation. */
#include <pspkernel.h>
#include <pspgu.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "charanim.h"
PSP_MODULE_INFO("Retained prop GE check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
typedef struct {float u,v;unsigned color;float x,y,z;} DrawVert;
static const CharLight *scene_light[2];
static int recovery_active,event_actor_material,spray_hud_lighting,ge_packets_active;
static float hud_reciprocal_scale=1.f,hud_depth_shift;
static const float (*material_planes)[4];
#include "char_material_cache.inc"
static unsigned list[65536] __attribute__((aligned(64)));
static unsigned call[65536] __attribute__((aligned(64)));
static unsigned short reference[480*272];
static DrawVert geometry[8][128],pressure[128];
int main(void)
{
    FILE *out=fopen("resident-ge-result.txt","wb");if(!out)return 1;
    fputs("START\n",out);fflush(out);
    JgcHeader header={.n_batches=1};JgcBatch batch={.n_vert=128,.n_idx=126,.flags=0x1000};
    Chars c={.h=&header,.batch=&batch,.vert_stride=40};unsigned owners[9]={0};
    const CharLight light={{-1,-.71f,-1},.95f,.47f,{0xffffffffu,0},0};scene_light[0]=&light;
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);
    sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);sceGuDisable(GU_CULL_FACE);sceGuDisable(GU_TEXTURE_2D);sceGuDisable(GU_BLEND);
    sceGuClearColor(0xff000000);sceGuFinish();sceGuSync(0,0);
    unsigned errors=0,frames=0,blocked=0;
    for(unsigned view=0;view<12;view++)for(unsigned mode=0;mode<2;mode++) {
        material_cache_frame_end();material_resident_enabled=mode;material_cache_readonly=view%3!=1;ge_packets_active=1;
        unsigned revision=view/3+1;
        for(unsigned i=0;i<8;i++)for(unsigned k=0;k<128;k++) {
            unsigned corner=k%3;float x=20+i*54,y=40+revision*12;
            geometry[i][k]=(DrawVert){.color=0xff000000u|((30+i*25)<<16)|(50+revision*35),
                .x=x+(corner==1 ? 42:corner==2 ? 21:0),.y=y+(corner==2 ? 100:0)};
        }
        /* GU_CALL is only recorded here. The GE cannot read any submitted
           vertices until AFTER the cache pressure below. */
        sceGuStart(GU_CALL,call);
        for(unsigned i=0;i<8;i++) {
            chars_material_cache_scope(owners+i,revision);
            MaterialCacheEntry *entry=material_cache_lookup(&c,&batch);if(!entry)return 2;
            int hit=entry->bank!=NULL;
            if(!hit && !material_cache_store(entry,&c,&batch,geometry[i]))return 3;
            DrawVert *v=material_cache_resident(entry,hit);
            if(!v) {
                v=sceGuGetMemory(sizeof geometry[i]);memcpy(v,material_cache_vertices+entry->first,sizeof geometry[i]);
                if(!material_cache_readonly)for(unsigned k=0;k<128;k++)v[k].color=(v[k].color&0xffffffu)|0x66000000u;
            }
            sceGuDrawArray(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_TRANSFORM_2D,126,NULL,v);
        }
        sceGuFinish();
        forget_material_cache(&c);chars_material_cache_scope(owners+8,revision+1);
        MaterialCacheEntry *extra=material_cache_lookup(&c,&batch);if(!extra)return 4;
        int stored=material_cache_store(extra,&c,&batch,pressure);
        if(mode && material_cache_readonly){if(stored)errors++;else blocked++;}
        sceKernelDcacheWritebackAll();sceGuStart(GU_DIRECT,list);sceGuClear(GU_COLOR_BUFFER_BIT);
        sceGuCallList(call);sceGuFinish();sceGuSync(0,0);
        const volatile unsigned short *pixels=(void *)0x44000000;unsigned different=0,nonempty=0;
        for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++) {
            unsigned short p=pixels[y*512+x];if(p)nonempty++;
            if(!mode)reference[y*480+x]=p;else different+=p!=reference[y*480+x];
        }
        if(different || !nonempty)errors++;
        material_cache_frame_end();ge_packets_active=0;frames++;
        fprintf(out,"FRAME view=%u mode=%u different=%u nonempty=%u blocked=%u\n",view,mode,different,nonempty,blocked);fflush(out);
    }
    fprintf(out,"END frames=%u blocked=%u errors=%u\n",frames,blocked,errors);
    fclose(out);sceGuTerm();sceKernelExitGame();return errors!=0;
}
