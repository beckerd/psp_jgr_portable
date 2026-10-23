#ifndef JGR_ME_QUEUE_H
#define JGR_ME_QUEUE_H
/* Main-thread producer, ME consumer. Control/descriptors use uncached aliases;
   job buffers retain their existing full-cache-line ownership rules. */
#define JGR_ME_QUEUE_CAPACITY 4u
#define JGR_ME_QUEUE_FREE 0u
#define JGR_ME_QUEUE_PENDING 1u
#define JGR_ME_QUEUE_DONE 2u
#define JGR_ME_QUEUE_CANCELLED 3u
typedef struct {
    volatile unsigned state,ticket,function,argument,chunks,ticks,maximum;
} __attribute__((aligned(64))) JgrMeQueueEntry;
typedef struct {
    volatile unsigned read,write;
    JgrMeQueueEntry entry[JGR_ME_QUEUE_CAPACITY] __attribute__((aligned(64)));
} __attribute__((aligned(64))) JgrMeQueue;
/* A nonzero ticket owns its slot and borrowed inputs until wait returns >=0.
   Full/offline returns zero without taking ownership. Wait returns 1 for
   published results, 0 after reset fencing, -1 while the worker still owns it.
   Waiting for one ticket never waits for later jobs. Audio has priority. */
unsigned me_queue_begin(int (*chunk)(int),int argument);
int me_queue_wait(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum);
#endif
