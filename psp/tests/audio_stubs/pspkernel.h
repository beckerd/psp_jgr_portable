/* Single-thread transport for enemy-audio tests. The asynchronous message
 * test provides real pthread semaphores/threads before including this file. */
#ifndef JGR_AUDIO_TEST_PSPKERNEL_H
#define JGR_AUDIO_TEST_PSPKERNEL_H
#include <assert.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
typedef int SceUID;
typedef unsigned SceSize;
#define PSP_O_RDONLY O_RDONLY
#define sceIoOpen open
#define sceIoRead read
#define sceIoClose close
static int test_semas[8],test_sema_next;
static inline unsigned sceKernelGetSystemTimeLow(void)
{struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (unsigned)((uint64_t)t.tv_sec*1000000+t.tv_nsec/1000);}
static inline int sceKernelDelayThread(unsigned us)
{struct timespec t={us/1000000,(us%1000000)*1000};return nanosleep(&t,NULL);}
static inline int sceKernelCreateSema(const char *name,int attr,int count,int maximum,void *option)
{(void)name;(void)attr;(void)option;assert(maximum==1 && test_sema_next<7);test_semas[++test_sema_next]=count;return test_sema_next;}
static inline int sceKernelWaitSema(int id,int count,unsigned *timeout)
{(void)timeout;assert(id>0 && id<8 && test_semas[id]>=count);test_semas[id]-=count;return 0;}
static inline int sceKernelSignalSema(int id,int count)
{assert(id>0 && id<8);if(test_semas[id]+count>1)return -1;test_semas[id]+=count;return 0;}
static inline int sceKernelDeleteSema(int id)
{assert(id>0 && id<8);return 0;}
/* No radio thread is needed by enemy playback. Exercise its normal failure
 * fallback instead of claiming to start a worker that never executes. */
static inline int sceKernelCreateThread(const char *name,int (*entry)(SceSize,void *),int priority,unsigned stack,unsigned attr,void *option)
{(void)name;(void)entry;(void)priority;(void)stack;(void)attr;(void)option;return -1;}
static inline int sceKernelStartThread(int id,unsigned size,void *args)
{(void)id;(void)size;(void)args;assert(0);return -1;}
static inline int sceKernelWaitThreadEnd(int id,unsigned *timeout)
{(void)id;(void)timeout;assert(0);return -1;}
static inline int sceKernelDeleteThread(int id)
{(void)id;assert(0);return -1;}
static inline void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned n){(void)p;(void)n;}
static inline void sceKernelDcacheInvalidateRange(void *p,unsigned n){(void)p;(void)n;}
#endif
