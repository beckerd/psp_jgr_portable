#ifndef JGR_SHADOW_BUFFER_H
#define JGR_SHADOW_BUFFER_H
#include <malloc.h>
#ifdef __PSP__
#include "heap_budget.h"
#endif
/* Scene assets load in the same heap. Preserve the 128 KiB headroom used
   by the character visual pipeline. Only query the budget on allocation. */
static inline void *shadow_buffer_alloc(unsigned bytes)
{
#ifdef __PSP__
    HeapBudget budget=heap_budget_read((unsigned)mallinfo().fordblks);
    if(budget.valid && budget.available<bytes+128u*1024u)return NULL;
#endif
    return memalign(64,bytes);
}
#endif
