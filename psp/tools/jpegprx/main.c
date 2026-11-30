#include <pspkernel.h>
#include "../../src/graffiti_jpeg.h"

PSP_MODULE_INFO("JGR Picture Import",0,1,0);
/* Firmware module-thread descriptors (field count, priority, stack, attrs).
   The generic user-module default stack is larger than the free kernel
   partition while gameplay owns its heap. */
const unsigned module_start_thread_parameter[4]={3,0x20,32768,PSP_THREAD_ATTR_USER};
const unsigned module_stop_thread_parameter[4]={3,0x20,4096,PSP_THREAD_ATTR_USER};
extern void *jgr_jpeg_call(JgrJpegAlloc,uintptr_t,void *,size_t);
static const JgrJpegArgs *request;

void *jgr_picture_memory(void *old,size_t bytes)
{
    return jgr_jpeg_call(request->allocate,request->game_gp,old,bytes);
}
int module_start(SceSize bytes,void *argp)
{
    const JgrJpegArgs *args=argp;
    if(bytes!=sizeof *args || !args || args->abi!=JGR_JPEG_ABI || !args->allocate ||
       !args->result || !args->path || !args->pixels || !args->dist || args->size>2)return -1;
    request=args;
    *args->result=jgr_picture_decode(args->path,args->size,args->pixels,args->dist,args->scratch_budget);
    request=NULL;
    return 0;
}
int module_stop(SceSize bytes,void *argp){(void)bytes;(void)argp;return 0;}
