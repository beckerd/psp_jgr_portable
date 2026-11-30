#include "graffiti_jpeg.h"
#include "graffiti_library.h"
#include "heap_budget.h"
#include <pspkernel.h>
#include <malloc.h>
#include <stdlib.h>
#if JGR_BUNDLED_RUNTIME
#include "portable_bundle.h"
#endif

/* All successful JPEG scratch allocations live together until the last
   sample row. Charge each request in full, including a realloc's transient
   storage, without reclaiming allowance during the synchronous import. */
static size_t scratch_left;
static int limit_hit;
static void *image_memory(void *old,size_t bytes)
{
    if(!bytes){free(old);return NULL;}
    if(scratch_left<JGR_JPEG_ALLOC_OVERHEAD || bytes>scratch_left-JGR_JPEG_ALLOC_OVERHEAD){
        limit_hit=1;
        return NULL;
    }
    void *ptr=old ? realloc(old,bytes):calloc(1,bytes);
    if(ptr)scratch_left-=bytes+JGR_JPEG_ALLOC_OVERHEAD;
    else limit_hit=1; /* Fragmentation can defeat an aggregate budget. */
    return ptr;
}
int graffiti_jpeg_read(const char *path,unsigned size,unsigned short *pixels,unsigned char *dist)
{
    if(!path || size>=3 || !pixels || !dist)return -1;
#if JGR_BUNDLED_RUNTIME
    char helper[PORTABLE_BUNDLE_PATH_MAX];
    if(portable_bundle_path(PORTABLE_BUNDLE_JPEG,helper,sizeof helper)<0)return -1;
#else
    const char *helper="jgr_jpeg.prx";
#endif
    /* Sample before starting the module thread. If the SDK heap reservation
       is unknown, count only the bytes newlib already has on its free list. */
    unsigned free_bytes=mallinfo().fordblks;
    HeapBudget heap=heap_budget_read(free_bytes);
    unsigned available=heap.valid ? heap.available:free_bytes;
    const unsigned reserve=2u*1024*1024+16u*1024;
    if(available<=reserve)return GRAFFITI_ART_TOO_LARGE;
    scratch_left=available-reserve;
    limit_hit=0;
    SceUID module=sceKernelLoadModule(helper,0,NULL);
    if(module<0)return -1;
    int decoded=-1,status=0;
    JgrJpegArgs args={JGR_JPEG_ABI,size,path,pixels,dist,image_memory,0,&decoded,scratch_left};
    __asm__ volatile("move %0,$gp":"=r"(args.game_gp));
    /* Run to completion on the module start thread. Decoder buffers come
       from the game's existing heap and all are freed before it returns. */
    int started=sceKernelStartModule(module,sizeof args,&args,&status,NULL);
    if(started>=0 && status==0) {
        int stopped=sceKernelStopModule(module,0,NULL,&status,NULL);
        if(stopped<0 || status<0)return -1;
    }else decoded=-1;
    if(sceKernelUnloadModule(module)<0)return -1;
    return limit_hit ? GRAFFITI_ART_TOO_LARGE:decoded;
}
