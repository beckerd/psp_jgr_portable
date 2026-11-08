#include "diagnostics.h"
#include <stdint.h>
#include <pspkernel.h>
#include "ge_writeback.h"

/* PSPSDK guInternal.h's list prefix, also checked against the installed
   sceGuStart/CheckList disassembly. No context state/layout is duplicated.
   Both pointers must use the same alias for CheckList's subtraction. */
#include "ge_list.h"
static int active;
static int allocating;
static unsigned batch_depth;
static int publication_id=-1;
static void *published_cursor;
static unsigned city_mode=GE_CITY_CHUNKS,city_batched,city_kicks,city_kick_limit;
static unsigned publications,writeback_us,frames;
static uintptr_t city_append_cursor;
static unsigned range_publications,range_bytes,full_publications;
#if JGR_GEOMETRY_PROBE
static int deferred,deferred_id=-1;
static void *deferred_start,*deferred_end;
#endif
void ge_writeback_defer(int enabled,void *arena)
{
#if JGR_GEOMETRY_PROBE
    deferred=enabled;deferred_id=-1;deferred_start=arena;deferred_end=NULL;
#else
    (void)enabled;(void)arena;
#endif
}
int __real_sceGeListUpdateStallAddr(int id,void *address);
static int publish(int id,void *address)
{
    if(active) {
        unsigned started=JGR_PROFILE_CLOCK();
        /* GetMemory's callers can fill allocations older than the last
           published command. Flush all dirty cache lines at the boundary,
           rather than just an advancing command/vertex range. */
        uintptr_t end=(uintptr_t)address,first=city_append_cursor&~(uintptr_t)63u;
        uintptr_t last=(end+63u)&~(uintptr_t)63u;
        /* A bounded city chunk owns its newly appended bytes. Limit range
           walking to half the 16 KiB cache; larger chunks retain the fixed
           whole-cache operation. Never narrow generic/older-allocation
           publication or accept a different SDK list/alias. */
        if(city_append_cursor && end>=city_append_cursor &&
           address==(void *)gu_list->current && last>=first && last-first<=8192u) {
            if(last>first)sceKernelDcacheWritebackRange((void *)first,(unsigned)(last-first));
            range_publications++;range_bytes+=(unsigned)(last-first);
        } else {sceKernelDcacheWritebackAll();full_publications++;}
        if(city_append_cursor)city_append_cursor=end;
        writeback_us+=JGR_PROFILE_CLOCK()-started;publications++;
    }
#if JGR_GEOMETRY_PROBE
    if(deferred) {
        deferred_id=id;deferred_end=address;
        /* The diagnostic alone retains the normal syscall/flush counts. */
        return __real_sceGeListUpdateStallAddr(id,deferred_start);
    }
#endif
    return __real_sceGeListUpdateStallAddr(id,address);
}
static void publish_cursor(void)
{
    /* The first SDK draw supplies the DIRECT list id. If an empty prefix
       has not published yet, Finish still releases the list normally. */
    if(publication_id>=0 && gu_list->current!=published_cursor &&
       publish(publication_id,gu_list->current)>=0)
        published_cursor=gu_list->current;
}
void ge_writeback_batch_begin(void)
{
    if(!active)return;
    if(batch_depth)city_append_cursor=0; /* nested generic writers may revisit old allocations */
    if(!batch_depth)publish_cursor();
    batch_depth++;
}
void ge_writeback_batch_end(void)
{
    if(!active || !batch_depth)return;
    if(!--batch_depth)publish_cursor();
}
void ge_writeback_city_mode(unsigned mode)
{
    if(!city_batched && mode<GE_CITY_MODES)city_mode=mode;
}
void ge_writeback_city_begin(void)
{
    if(!active || city_mode==GE_CITY_STREAMED)return;
    ge_writeback_batch_begin();city_batched=1;city_kicks=0;
    /* ge_submit normally requests publication every 32 draws. Release at
       every second request (~64 draws), not in one late city-sized burst.
       SDK-direct draws may request sooner; each request is a safe boundary. */
    city_kick_limit=city_mode==GE_CITY_CHUNKS ? 2:0;
}
void ge_writeback_city_append_begin(void)
{
    ge_writeback_city_begin();
    /* Only the outer, batched city owns this promise. Streamed reference
       draws and unexpected nested callers keep the general publication. */
    if(active && city_batched && batch_depth==1 && publication_id>=0 &&
       published_cursor==(void *)gu_list->current)
        city_append_cursor=(uintptr_t)gu_list->current;
}
void ge_writeback_city_end(void)
{
    if(!city_batched)return;
    ge_writeback_batch_end();city_append_cursor=0;city_batched=city_kicks=city_kick_limit=0;
}
int ge_writeback_release(void)
{
#if JGR_GEOMETRY_PROBE
    int held=deferred;deferred=0;
    if(held)return deferred_id<0 ? -1:__real_sceGeListUpdateStallAddr(deferred_id,deferred_end);
#endif
    return 0;
}

void ge_writeback_begin(void *arena)
{
    batch_depth=0;publication_id=-1;published_cursor=NULL;
    city_append_cursor=0;
    city_batched=city_kicks=city_kick_limit=0;
#ifndef JGR_UNCACHED_GE_LIST
    /* Start writes a small prefix through the SDK's uncached alias. The
       previous list is fenced and its final writeback is complete. Discard
       stale cached copies of ONLY that prefix before switching aliases. */
    uintptr_t start=(uintptr_t)arena&~(uintptr_t)0x40000000u;
    uintptr_t current=(uintptr_t)gu_list->current&~(uintptr_t)0x40000000u;
    if(current>start)sceKernelDcacheInvalidateRange((void *)start,(current-start+63)&~63u);
    gu_list->start=(unsigned *)start;gu_list->current=(unsigned *)current;
    active=1;frames++;
#else
    (void)arena;
#endif
}
void ge_writeback_end(void)
{
    /* Finish must remain live even if a caller leaves a scope open. */
    if(batch_depth){batch_depth=1;ge_writeback_batch_end();}
    city_batched=city_kicks=city_kick_limit=0;
    city_append_cursor=0;
    active=0;
}
void ge_writeback_profile(unsigned out[3])
{out[0]=publications;out[1]=writeback_us;out[2]=frames;publications=writeback_us=frames=0;}
void ge_writeback_totals(unsigned out[3])
{out[0]=publications;out[1]=writeback_us;out[2]=frames;}
void ge_writeback_range_totals(unsigned out[3])
{out[0]=range_publications;out[1]=range_bytes;out[2]=full_publications;}

void *__real_sceGuGetMemory(int size);
void *__wrap_sceGuGetMemory(int size)
{
    /* Allocation contains a jump, not a draw. Let the next draw/Finish
       publish it together with the vertices the caller is about to fill.
       Avoid a whole-cache writeback and a kernel call for every tiny
       clipped triangle allocation. Nested CALL lists keep SDK behavior. */
    allocating++;
    void *p=__real_sceGuGetMemory(size);
    allocating--;
    return p;
}
int __wrap_sceGeListUpdateStallAddr(int id,void *address)
{
    if(active && allocating)return 0;
    if(active) {
        publication_id=id;
        if(batch_depth) {
            if(!city_kick_limit || batch_depth>1 || ++city_kicks<city_kick_limit)return 0;
            city_kicks=0;
        }
    }
    int result=publish(id,address);
    if(active && result>=0)published_cursor=address;
    return result;
}
