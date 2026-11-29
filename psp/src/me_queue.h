#ifndef JGR_ME_QUEUE_H
#define JGR_ME_QUEUE_H
/* Main-thread producer, ME consumer. Control/descriptors use uncached aliases;
   job buffers retain their existing full-cache-line ownership rules. */
/* The original queue's header has a dedicated 64-byte cache line. The
   request and acknowledgement use its previously zero-filled padding. */
#define JGR_ME_SHADOW_REQUEST 0x53485131u
#define JGR_ME_SHADOW_READY   0x53484131u
#define JGR_ME_QUEUE_CAPACITY 8u
#define JGR_ME_QUEUE_FREE 0u
#define JGR_ME_QUEUE_PENDING 1u
#define JGR_ME_QUEUE_DONE 2u
#define JGR_ME_QUEUE_CANCELLED 3u
typedef struct {
    volatile unsigned state,ticket,function,argument,chunks,ticks,maximum,cancel,priority;
} __attribute__((aligned(64))) JgrMeQueueEntry;
typedef struct {
    volatile unsigned read,write,shadow_protocol;
    JgrMeQueueEntry entry[JGR_ME_QUEUE_CAPACITY] __attribute__((aligned(64)));
    JgrMeQueueEntry idle; /* optional work; never precedes foreground tickets */
    JgrMeQueueEntry shadow; /* appended for negotiated helpers; below idle sky */
} __attribute__((aligned(64))) JgrMeQueue;
typedef char JgrMeQueueLegacyLayout[(__builtin_offsetof(JgrMeQueue,entry)==64 &&
    __builtin_offsetof(JgrMeQueue,shadow)==640)?1:-1];
/* A nonzero ticket owns its slot and borrowed inputs until wait returns >=0.
   Full/offline returns zero without taking ownership. Wait returns 1 for
   published results, 0 after reset fencing, -1 while the worker still owns it.
   Tickets retire independently. Current-frame jobs precede visual jobs;
   audio has priority over both at every bounded chunk boundary. */
unsigned me_queue_begin(int (*chunk)(int),int argument);
/* Next-frame visual work yields at every chunk to current-frame work. */
unsigned me_queue_begin_visual(int (*chunk)(int),int argument);
/* Same priority, for callers which already published every borrowed asset
   and isolated job buffer. Does not flush unrelated CPU cache lines. */
unsigned me_queue_begin_visual_published(int (*chunk)(int),int argument);
/* Poll and wait accept either three timing outputs or three null pointers
   when the caller only needs the ticket's completion status. */
int me_queue_wait(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum);
/* Nonblocking retirement/cancellation for speculative foreground work.
   A cancel request does not surrender ownership: poll/wait must acknowledge
   it before the producer reuses buffers or frees borrowed assets. */
int me_queue_poll(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum);
void me_queue_cancel(unsigned ticket);
/* One opportunistic job, below audio and every foreground queue chunk.
   Poll/cancel never sleep, stop or fence the ME. Cancellation is acknowledged
   at a chunk boundary; inputs remain borrowed until poll returns >=0.
   The blocking wait is for resource teardown only, never the draw deadline. */
unsigned me_idle_begin(int (*chunk)(int),int argument);
/* Same idle priority/ownership, for immutable assets already published by
   their loader and a caller which explicitly publishes its job buffers. */
unsigned me_idle_begin_published(int (*chunk)(int),int argument);
int me_idle_poll(unsigned ticket);
void me_idle_cancel(unsigned ticket);
int me_idle_wait(unsigned ticket);
/* Shadows use a dedicated slot after sky. The caller must publish its own
   cache lines before begin. Poll returns 1 on completion, 0 on retirement
   after cancellation/reset, or -1 while the ME still owns the buffers. */
int me_shadow_available(void);
unsigned me_shadow_begin_published(int (*chunk)(int),int argument);
int me_shadow_poll(unsigned ticket);
void me_shadow_cancel(unsigned ticket);
#endif
