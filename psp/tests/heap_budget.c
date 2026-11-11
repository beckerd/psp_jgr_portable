/* The SDK reserves the whole heap before malloc commits most of it. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <pspsysmem.h>
#include "heap_budget.h"
SceUID __psp_heap_blockid;
static SceUID next_block=7,last_partition;
static const char *last_name;
static int last_type;
static unsigned last_size,alloc_calls,head_calls,break_calls;
static void *last_address;
static uintptr_t base=0x08800000u,current=0x08808000u;
SceUID __real_sceKernelAllocPartitionMemory(SceUID partition,const char *name,
                                           int type,SceSize size,void *address)
{
    alloc_calls++;last_partition=partition;last_name=name;last_type=type;
    last_size=size;last_address=address;return next_block;
}
void *sceKernelGetBlockHeadAddr(SceUID block)
{assert(block==__psp_heap_blockid);head_calls++;return (void *)base;}
void *_sbrk(int increment)
{assert(!increment);break_calls++;return (void *)current;}
extern SceUID __wrap_sceKernelAllocPartitionMemory(SceUID,const char *,int,SceSize,void *);
static void reserve(SceUID partition,const char *name,unsigned size)
{
    unsigned calls=alloc_calls,heads=head_calls,breaks=break_calls;
    void *address=(void *)(uintptr_t)0x12340000u;
    assert(__wrap_sceKernelAllocPartitionMemory(partition,name,1,size,address)==next_block);
    assert(alloc_calls==calls+1 && head_calls==heads && break_calls==breaks);
    assert(last_partition==partition && last_name==name && last_type==1);
    assert(last_size==size && last_address==address);
}
int main(void)
{
    assert(!heap_budget_read(4096).valid && !break_calls);
    reserve(2,"heap_block",16u*1024u*1024u);__psp_heap_blockid=7;
    HeapBudget b=heap_budget_read(4096);
    assert(b.valid && b.capacity==16u*1024u*1024u && b.committed==32768);
    assert(b.uncommitted==b.capacity-32768 && b.available==b.capacity-28672);
    /* Free list alone is tiny even though the reserved tail is usable. */
    current=base+15u*1024u*1024u;b=heap_budget_read(512u*1024u);
    assert(b.valid && b.uncommitted==1024u*1024u && b.available==1536u*1024u);
    /* Trimming malloc's arena returns capacity to the uncommitted tail. */
    current-=1024u*1024u;b=heap_budget_read(512u*1024u);
    assert(b.valid && b.available==2560u*1024u);
    next_block=-1;reserve(2,"heap_block",100);assert(heap_budget_read(0).capacity==16u*1024u*1024u);
    next_block=8;reserve(2,"audio",100);reserve(1,"heap_block",100);reserve(2,NULL,100);
    assert(heap_budget_read(0).valid);__psp_heap_blockid=8;assert(!heap_budget_read(0).valid);
    reserve(2,"heap_block",1024);current=base+512;
    assert(heap_budget_read(128).available==640);
    assert(!heap_budget_read(513).valid);
    current=base-1;assert(!heap_budget_read(0).valid);
    current=base+1024;assert(!heap_budget_read(0).valid);
    current=(uintptr_t)-1;assert(!heap_budget_read(0).valid);
    current=base+512;uintptr_t saved=base;base=0;assert(!heap_budget_read(0).valid);base=saved;
    reserve(2,"heap_block",0);assert(!heap_budget_read(0).valid);
    puts("heap budget checks passed");return 0;
}
