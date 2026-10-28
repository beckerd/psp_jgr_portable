/* SDK/GE integration fixture: publish the same cached commands and transient
   vertices live, behind the diagnostic stall, or in a city batch. Run with actual PSP SDK;
   emulator validates list lifetime/output, not physical memory timing. */
#include <pspkernel.h>
#include <pspgu.h>
#include <pspge.h>
#include <stdio.h>
#include <stdint.h>
#include "ge_writeback.h"
#include "ge_submit.h"
PSP_MODULE_INFO("Geometry publication test",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER);
static unsigned list[16384] __attribute__((aligned(64)));
static unsigned call[64] __attribute__((aligned(64)));
struct V {unsigned color;short x,y,z;};
static struct V cached[2] __attribute__((aligned(64)))={
    {0xffee2244u,10,10,0},{0xffee2244u,470,30,0}};
#define VFMT (GU_COLOR_8888|GU_VERTEX_16BIT|GU_TRANSFORM_2D)
static unsigned hash(void)
{
    const volatile uint16_t *p=(void *)((uintptr_t)sceGeEdramGetAddr()|0x40000000u);
    unsigned h=2166136261u;
    for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++)h=(h^p[y*512+x])*16777619u;
    return h;
}
int main(void)
{
    FILE *trace=fopen("geometry-ge-progress.txt","wb");
#define TRACE(s) do{if(trace){fprintf(trace,"%s\n",s);fflush(trace);}}while(0)
    TRACE("start");
    sceKernelDcacheWritebackInvalidateAll();TRACE("before GU init");sceGuInit();TRACE("GU initialized");
    sceGuStart(GU_DIRECT,list);
    TRACE("init list started");
    sceGuDrawBuffer(GU_PSM_5650,0,512);sceGuDispBuffer(480,272,(void *)0x44000,512);
    sceGuDepthBuffer((void *)0x88000,512);sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);
    sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);sceGuDisable(GU_DEPTH_TEST);sceGuDisable(GU_TEXTURE_2D);
    sceGuFinish();TRACE("init list finished");sceGuSync(0,0);TRACE("init list synced");
    sceGuStart(GU_CALL,call);sceGuDisable(GU_BLEND);sceGuColor(0xffffffffu);
    sceGuDrawArray(GU_SPRITES,VFMT,2,NULL,cached);sceGuFinish();
    TRACE("initialized");
    unsigned reference=0,errors=0;
    unsigned live_publications=0,batch_publications=0,chunk_publications=0;
    for(unsigned n=0;n<12;n++) {
        TRACE("before hash");
#if JGR_GEOMETRY_PROBE
        unsigned mode=n%4,deferred=mode==3;
#else
        unsigned mode=n%3,deferred=0;
#endif
        unsigned batched=mode!=GE_CITY_STREAMED,chunked=mode==GE_CITY_CHUNKS;
        unsigned before=hash(),prefix=0;
        TRACE("begin");
        ge_writeback_defer(deferred,list);sceGuStart(GU_DIRECT,list);ge_writeback_begin(list);
        ge_writeback_city_mode(deferred ? GE_CITY_WHOLE:mode);
        ge_submit_reset();
        sceGuClearColor(0xff233455u);sceGuClear(GU_COLOR_BUFFER_BIT);sceGuCallList(call);
        struct V *older=sceGuGetMemory(2*sizeof *older);
        older[0]=(struct V){0xffffffffu,0,0,0};older[1]=older[0];
        ge_writeback_city_begin();
        if(batched && !deferred) {
            sceKernelDelayThread(2000);prefix=hash();
            if(sceGeDrawSync(1)!=PSP_GE_LIST_STALL_REACHED || prefix==before)errors++;
        }
        for(unsigned k=0;k<173;k++) {
            unsigned column=k%32;
            struct V *v=sceGuGetMemory(2*sizeof *v);
            v[0]=(struct V){0xff1199eeu,(short)(column*13),40,0};
            v[1]=(struct V){0xff1199eeu,(short)(column*13+10),220,0};
            ge_submit_draw(GU_SPRITES,VFMT,2,NULL,v);
        }
        /* Fill an allocation from before the boundary; the final draw also
           exercises a command tail shorter than the 32-draw publication. */
        older[0]=(struct V){0xff77ee11u,100,100,0};older[1]=(struct V){0xff77ee11u,400,120,0};
        ge_submit_draw(GU_SPRITES,VFMT,2,NULL,older);
        if(batched && !deferred) {
            sceKernelDelayThread(2000);
            if(sceGeDrawSync(1)!=PSP_GE_LIST_STALL_REACHED)errors++;
            if(chunked ? (hash()==prefix || hash()==reference):hash()!=prefix)errors++;
        }
        ge_writeback_city_end();
        if(batched && !deferred) {
            sceKernelDelayThread(2000);
            /* Completion before Finish proves the batch released its tail. */
            if(sceGeDrawSync(1)!=PSP_GE_LIST_STALL_REACHED || hash()!=reference)errors++;
        }
        sceGuFinish();
        TRACE("finished");
        if(deferred) {
            sceKernelDelayThread(2000);
            if(sceGeDrawSync(1)!=PSP_GE_LIST_STALL_REACHED || hash()!=before)errors++;
        }
        if(ge_writeback_release()<0)errors++;
        ge_writeback_end();TRACE("released");sceGuSync(0,0);TRACE("synced");
        unsigned current=hash();if(!n)reference=current;else if(current!=reference)errors++;
        unsigned counts[3];ge_writeback_profile(counts);
        if(!n)live_publications=counts[0];
        if(mode==GE_CITY_WHOLE && !batch_publications)batch_publications=counts[0];
        if(chunked && !chunk_publications)chunk_publications=counts[0];
    }
    if(batch_publications>=live_publications)errors++;
    if(chunk_publications>=live_publications || chunk_publications<=batch_publications)errors++;
    FILE *out=fopen("geometry-ge-result.txt","wb");
    if(out){fprintf(out,"errors=%u frames=12 hash=%08x live_publications=%u batch_publications=%u chunk_publications=%u\n",
        errors,reference,live_publications,batch_publications,chunk_publications);fclose(out);}
    if(trace)fclose(trace);
    sceGuTerm();sceKernelExitGame();return errors ? 1:0;
}
