#ifndef JGR_ME_QUEUE_H
#define JGR_ME_QUEUE_H
/* Main-thread producer, ME consumer. Control/descriptors use uncached aliases;
   job buffers retain their existing full-cache-line ownership rules. */
#define JGR_ME_QUEUE_CAPACITY 8u
#define JGR_ME_QUEUE_FREE 0u
#define JGR_ME_QUEUE_PENDING 1u
#define JGR_ME_QUEUE_DONE 2u
#define JGR_ME_QUEUE_CANCELLED 3u
typedef struct {
    volatile unsigned state,ticket,function,argument,chunks,ticks,maximum,cancel,priority;
} __attribute__((aligned(64))) JgrMeQueueEntry;
typedef struct {
    volatile unsigned read,write;
    JgrMeQueueEntry entry[JGR_ME_QUEUE_CAPACITY] __attribute__((aligned(64)));
    JgrMeQueueEntry idle; /* optional work; never precedes foreground tickets */
} __attribute__((aligned(64))) JgrMeQueue;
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
int me_idle_poll(unsigned ticket);
void me_idle_cancel(unsigned ticket);
int me_idle_wait(unsigned ticket);
#endif
