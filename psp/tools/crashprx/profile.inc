/* Optional raw CPU counters, requested only by the geometry diagnostic.
   No user MMIO mapping, firmware patches, profiler-mode changes or new
   worker. A registered syscall stamps on the calling main thread.
   Global counters include interrupts/other threads; report preemption. */
#include <pspintrman_kernel.h>
#include <pspsdk.h>
static unsigned hw_saved[21];
static int hw_owned;
static volatile unsigned *const hw_regs=(volatile unsigned *)0xbc400000u;
static void hw_release(void)
{
    if(!hw_owned)return;
    unsigned key=sceKernelCpuSuspendIntr();
    hw_regs[0]=0;__asm__ volatile("sync" ::: "memory");
    for(unsigned i=1;i<21;i++)hw_regs[i]=hw_saved[i];
    hw_regs[0]=hw_saved[0];__asm__ volatile("sync" ::: "memory");
    hw_owned=0;sceKernelCpuResumeIntr(key);
}
static int hw_counter(unsigned command)
{
    if(!shared || !shared->hw.requested || sceKernelGetThreadId()!=shared->main_thread)return -1;
    if(command==JGR_HW_RELEASE){hw_release();return 0;}
    if(command==JGR_HW_CLAIM) {
        if(hw_owned)return -2;
        /* Threadman's profiling access mode. Never take counters from a
           firmware/debugger session even if it has momentarily stopped. */
        if(*(volatile unsigned *)0xbc000030u&0x300u)return -3;
        unsigned key=sceKernelCpuSuspendIntr();
        if(hw_regs[0]){sceKernelCpuResumeIntr(key);return -4;}
        for(unsigned i=0;i<21;i++)hw_saved[i]=hw_regs[i];
        for(unsigned i=1;i<21;i++)hw_regs[i]=0;
        hw_regs[0]=1;__asm__ volatile("sync" ::: "memory");
        hw_owned=1;sceKernelCpuResumeIntr(key);return 0;
    }
    if(command!=JGR_HW_STAMP || !hw_owned)return -5;
    /* Keep the scheduling counters and MMIO snapshot on the same side of
       a context switch. Only this short read/copy is interrupt-masked. */
    unsigned key=sceKernelCpuSuspendIntr();
    SceKernelThreadRunStatus status={.size=sizeof status};
    int result=sceKernelReferThreadRunStatus(shared->main_thread,&status);
    if(result<0){sceKernelCpuResumeIntr(key);return result;}
    unsigned values[JGR_HW_COUNTERS];
    for(unsigned i=0;i<JGR_HW_COUNTERS;i++)values[i]=hw_regs[i+1];
    for(unsigned i=0;i<JGR_HW_COUNTERS;i++)shared->hw.stamp.raw[i]=values[i];
    shared->hw.stamp.time_us=sceKernelGetSystemTimeLow();
    shared->hw.stamp.preempt_intr=status.intrPreemptCount;
    shared->hw.stamp.preempt_thread=status.threadPreemptCount;
    result=hw_regs[0]==1 ? 0:-6;
    sceKernelCpuResumeIntr(key);return result;
}
int jgr_geometry_counter(unsigned command)
{
    /* Firmware receives kernel-owned stack/shared buffers. Restore the
       caller's pointer-check mask on every success and failure return. */
    unsigned k1=pspSdkSetK1(0);
    int result=hw_counter(command);
    pspSdkSetK1(k1);return result;
}
