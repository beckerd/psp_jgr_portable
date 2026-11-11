#include <pspsysmem.h>
#include <stdint.h>
#include <string.h>
#include "heap_budget.h"

extern SceUID __psp_heap_blockid;
extern void *_sbrk(int increment);
extern SceUID __real_sceKernelAllocPartitionMemory(SceUID,const char *,int,SceSize,void *);
static SceUID reserved_block=-1;
static unsigned reserved_bytes;

/* Observe the SDK's successful reservation, without changing its size,
   placement or allocation order. No malloc, logging or extra kernel call
   inside the wrapper. Check the SDK's actual heap UID again when sampling;
   an unknown allocator must report unavailable rather than guess a budget. */
SceUID __wrap_sceKernelAllocPartitionMemory(SceUID partition,const char *name,
                                           int type,SceSize size,void *address)
{
    SceUID block=__real_sceKernelAllocPartitionMemory(partition,name,type,size,address);
    if(block>0 && partition==2 && name && !strcmp(name,"heap_block")) {
        reserved_bytes=size;reserved_block=block;
    }
    return block;
}

HeapBudget heap_budget_read(unsigned allocator_free)
{
    HeapBudget result={0};
    if(reserved_block<0 || reserved_block!=__psp_heap_blockid || !reserved_bytes)return result;
    uintptr_t base=(uintptr_t)sceKernelGetBlockHeadAddr(reserved_block);
    void *current=_sbrk(0); /* Read the break under the SDK's existing lock. */
    uintptr_t end=(uintptr_t)current;
    if(!base || current==(void *)-1 || end<base || end-base>=reserved_bytes)return result;
    unsigned committed=(unsigned)(end-base);
    if(allocator_free>committed)return result;
    result.valid=1;result.capacity=reserved_bytes;result.committed=committed;
    result.uncommitted=reserved_bytes-committed;
    result.available=allocator_free+result.uncommitted;
    return result;
}
