#ifndef JGR_HEAP_BUDGET_H
#define JGR_HEAP_BUDGET_H
typedef struct {
    unsigned valid,capacity,committed,uncommitted,available;
} HeapBudget;
/* Main-thread safe points only. The free list and uncommitted reserve are
   separate: neither alone describes the remaining newlib heap. Available
   is an aggregate sampled budget, not a largest-contiguous-allocation test. */
HeapBudget heap_budget_read(unsigned allocator_free);
#endif
