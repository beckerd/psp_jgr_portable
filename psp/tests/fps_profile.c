#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fps_profile.h"

static char output[32768];
static unsigned used;
#ifdef TEST_LOG_CHECKPOINT
static int logfd=1,spike_enabled;
static unsigned spike_log_us,spike_log_calls,spike_log_bytes,spike_log_errors;
enum {HANG_LOG_IO=1};
static unsigned hang_mark(unsigned phase){return phase;}
static unsigned sceKernelGetSystemTimeLow(void){return 0;}
static int sceIoWrite(int fd,const void *data,unsigned bytes)
{
    assert(fd==1 && bytes<sizeof output-used);
    memcpy(output+used,data,bytes);used+=bytes;output[used]=0;return bytes;
}
static void runtime_fps_dump(const char *reason);
#include "runtime_log.inc"
#else
static void runtime_log(const char *format,...)
{
    va_list args;va_start(args,format);
    int n=vsnprintf(output+used,sizeof output-used,format,args);va_end(args);
    assert(n>=0 && (unsigned)n<sizeof output-used);used+=(unsigned)n;
}
#endif
#include "runtime_fps.inc"

static void present(unsigned stage,uint32_t now)
{
    fps_profile_gameplay(stage,1);fps_profile_work(300,100,3,1);
    fps_profile_submit();fps_profile_present(now,1000,2000);
}
static FpsProfileTotal total(unsigned stage)
{FpsProfileTotal t;fps_profile_total(stage,&t);return t;}

static void cadence(unsigned us)
{
    for(unsigned i=0;i<=60;i++)present(1,100+i*us);
    FpsProfileTotal t=total(0);FpsProfileWindow w;
    assert(t.frames==60 && t.elapsed_us==60u*us && t.worst_us==us);
    assert(t.ge_us==60000 && t.vblank_us==120000);
    assert(t.ped_wait_us==18000 && t.render_wait_us==6000);
    assert(t.ped_jobs==180 && t.ped_fallbacks==60);
    assert(t.over_50ms==0 && t.over_100ms==0);
    assert(total(1).elapsed_us==t.elapsed_us && total(2).frames==0);
    assert(fps_profile_window_count()==1 && fps_profile_window(1,&w));
    assert(w.stage==1 && w.total.frames==60 && w.total.elapsed_us==t.elapsed_us);
    assert(used==0); /* Sampling never formats or writes a log. */
}
static void boundaries(void)
{
    present(1,100);present(1,40100);
    fps_profile_gameplay(1,1);fps_profile_submit();
    fps_profile_break(); /* Pause I/O invalidates an already submitted frame. */
    fps_profile_present(10000000,1,2);
    present(1,20000000);present(1,20040000);
    fps_profile_gameplay(1,0);fps_profile_submit();fps_profile_present(30000000,1,2);
    present(1,40000000);present(1,40040000);
    present(2,50000000);present(2,50050000);
    fps_profile_break();
    assert(total(0).frames==4 && total(0).elapsed_us==170000);
    assert(total(1).frames==3 && total(2).frames==1);
    assert(total(0).worst_us==50000 && fps_profile_window_count()==4);
    for(unsigned i=1;i<=4;i++) {
        FpsProfileWindow w;assert(fps_profile_window(i,&w));
        assert(w.total.frames==1 && w.stage==(i==4 ? 2:1));
    }
}
static void latching(void)
{
    present(1,100);
    fps_profile_gameplay(1,1);fps_profile_work(300,100,3,1);fps_profile_submit();
    /* Next frame's metadata must not relabel the previous presentation. */
    fps_profile_gameplay(2,1);fps_profile_work(900,400,5,2);
    fps_profile_present(40100,1000,2000);
    fps_profile_submit();fps_profile_present(80100,2000,3000);
    present(2,120100);
    assert(total(1).frames==1 && total(1).ped_wait_us==300);
    assert(total(2).frames==1 && total(2).ped_wait_us==300);
    /* A menu which never arms gameplay must not inherit its predecessor. */
    fps_profile_submit();fps_profile_present(9000000,1,2);
    present(2,10000000);present(2,10040000);
    assert(total(0).frames==3 && total(0).elapsed_us==120000);
}
static void wrap_and_hitches(void)
{
    uint32_t now=UINT32_MAX-20000u;present(1,now);
    now+=40000;present(1,now);present(1,now); /* zero interval ignored */
    now+=50001;present(1,now);now+=100001;present(1,now);
    assert(total(0).frames==3 && total(0).elapsed_us==190002);
    assert(total(0).over_50ms==2 && total(0).over_100ms==1);
    for(unsigned i=0;i<100000;i++){now+=50000;present(1,now);}
    assert(total(0).frames==100003 && total(0).elapsed_us==UINT64_C(5000190002));
    assert(total(0).worst_us==100001 && total(0).over_50ms==2);
}
static void retention_and_dump(void)
{
    unsigned now=100;present(1,now);
    for(unsigned i=0;i<1207;i++){now+=40000;present(1,now);}
    assert(used==0 && total(0).frames==1207);
    fps_profile_break();runtime_fps_dump("pause");
    assert(fps_profile_window_count()==21);
    FpsProfileWindow w;
    assert(!fps_profile_window(0,&w) && !fps_profile_window(5,&w));
    assert(fps_profile_window(6,&w) && w.serial==6 && w.total.frames==60);
    assert(fps_profile_window(21,&w) && w.total.frames==7);
    assert(!fps_profile_window(22,&w));
    assert(strstr(output,"windows=21 omitted_windows=5"));
    assert(strstr(output,"FPS_SUMMARY reason=pause stage=0 serial=21 frames=1207 elapsed_us=48280000 fps=25.000 frame_ms=40.000"));
    assert(strstr(output,"ge_wait_ms=1.000 vblank_ms=2.000 ped_wait_ms=0.300 render_wait_ms=0.100"));
    assert(strstr(output,"FPS_WINDOW reason=pause stage=1 serial=21 frames=7"));
    unsigned end=used;runtime_fps_dump("exit");assert(used==end);
    present(2,now+10000000);present(2,now+10050000);
    fps_profile_break();runtime_fps_dump("exit");
    assert(strstr(output+end,"omitted_windows=0"));
    assert(strstr(output+end,"FPS_WINDOW reason=exit stage=2 serial=22 frames=1"));
    assert(!strstr(output+end,"FPS_WINDOW reason=exit stage=1"));
}
#ifdef TEST_LOG_CHECKPOINT
static void checkpoint(void)
{
    assert(!runtime_verbose);
    runtime_log_deferred=1;runtime_log("gameplay event\n");
    for(unsigned i=0;i<=60;i++)present(1,100+i*40000);
    assert(used==0);
    /* Both ordinary events and FPS text must survive a formatting batch. */
    char batch[LOG_BATCH_SIZE];log_batch=batch;
    runtime_log_checkpoint("pause");
    assert(strstr(output,"gameplay event\n"));
    assert(strstr(output,"FPS_SUMMARY reason=pause stage=0 serial=1 frames=60 elapsed_us=2400000 fps=25.000"));
    assert(!runtime_log_queue.used && !log_batch_used);
    unsigned end=used;
    runtime_log_deferred=1;
    present(1,9000000);present(1,9040000);
    assert(used==end);
    logfd=-1;runtime_log_checkpoint("unavailable");assert(used==end);
    logfd=1;runtime_log_checkpoint("exit");
    assert(strstr(output+end,"FPS_SUMMARY reason=exit stage=0 serial=2 frames=61 elapsed_us=2440000 fps=25.000"));
    assert(!runtime_log_queue.used && !log_batch_used);
    end=used;runtime_log_checkpoint("exit");
    assert(!strstr(output+end,"FPS_SUMMARY"));log_batch=NULL;
}
#endif
int main(int argc,char **argv)
{
    assert(argc==2);
#ifdef TEST_LOG_CHECKPOINT
    if(!strcmp(argv[1],"checkpoint")){checkpoint();puts("FPS checks passed");return 0;}
#endif
    if(!strcmp(argv[1],"boundaries"))boundaries();
    else if(!strcmp(argv[1],"latching"))latching();
    else if(!strcmp(argv[1],"wrap"))wrap_and_hitches();
    else if(!strcmp(argv[1],"retention"))retention_and_dump();
    else cadence((unsigned)strtoul(argv[1],NULL,10));
    puts("FPS checks passed");return 0;
}
