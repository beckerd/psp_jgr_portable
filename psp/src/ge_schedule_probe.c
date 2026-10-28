#include "ge_schedule_probe.h"
#if JGR_GE_SCHEDULE_PROBE
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspge.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "ge_writeback.h"
#include "crash.h"
#include "me.h"
#include "audio.h"
#define SCHEDULE_BLOCKS 6u
#define SCHEDULE_WARMUP 20u
#define SCHEDULE_SAMPLES 60u
static const unsigned order[SCHEDULE_BLOCKS]={GE_CITY_STREAMED,GE_CITY_WHOLE,GE_CITY_CHUNKS,
    GE_CITY_CHUNKS,GE_CITY_WHOLE,GE_CITY_STREAMED};
typedef struct {
    unsigned frames,first_frame,last_frame,worst_us,ticks,pedestrians,fallbacks,publications;
    unsigned gpu_start_busy,gpu_end_busy,gpu_start_stalled,gpu_end_stalled,gpu_missing;
    unsigned observer_max_us;
    uint64_t elapsed_us,ge_us,vblank_us,observer_us;
    uint64_t cpu_us[FPS_CPU_PHASES],player_us[FPS_PLAYER_PHASES];
    uint64_t render_us[FPS_RENDER_DETAILS],work[FPS_CITY_WORK];
    FpsProfileScene scene;
    float clip[16],eye_drift2,forward_drift2;
} ScheduleBlock;
static struct {
    ScheduleBlock block[SCHEDULE_BLOCKS];
    unsigned requested,running,ready,saved,slot,at,age,error,stage;
    unsigned scene_frame,pending_frame,pending_mode,write_before,write_after;
    unsigned reference_valid,health_stops,health_timeouts,health_fallbacks;
    int gpu_start,gpu_end,pending_gpu_start,pending_gpu_end;
    float clip[16],reference_clip[16];FpsProfileScene reference;
} schedule;
typedef char ScheduleBudget[(sizeof schedule+sizeof order<=GE_SCHEDULE_PROBE_BYTES)?1:-1];

int ge_schedule_running(void){return schedule.running;}
static int health(int initial)
{
    MeProfile m;AudioMeProfile a;me_profile_snapshot(&m);audio_me_profile_read(&a);
    if(initial){schedule.health_stops=m.stops;schedule.health_timeouts=a.timeouts;schedule.health_fallbacks=a.fallbacks;}
    return m.available && a.enabled && m.stops==schedule.health_stops &&
        a.timeouts==schedule.health_timeouts && a.fallbacks==schedule.health_fallbacks;
}
static void finish(unsigned error)
{
    schedule.error=error;schedule.requested=schedule.running=0;schedule.ready=1;
    ge_writeback_city_mode(GE_CITY_CHUNKS);
}
void ge_schedule_request(void)
{
    if(schedule.requested || schedule.running || schedule.ready)return;
    memset(&schedule,0,sizeof schedule);schedule.requested=1;
}
void ge_schedule_cancel(void)
{if(schedule.requested || schedule.running)finish(1);}
void ge_schedule_logic_begin(void)
{schedule.gpu_start=schedule.gpu_end=-1;}
void ge_schedule_player_gpu(unsigned ending,int status)
{
    if(!schedule.running)return;
    if(ending)schedule.gpu_end=status;
    else if(schedule.gpu_start<0)schedule.gpu_start=status;
}
void ge_schedule_scene(unsigned frame,unsigned stage,int eligible,const float clip[16])
{
    if(!schedule.running && !schedule.requested)return;
    if(!eligible || (schedule.stage && schedule.stage!=stage)){finish(1);return;}
    if(schedule.requested) {
        if(!health(1)){finish(3);return;}
        schedule.requested=0;schedule.running=1;schedule.stage=stage;
    }
    schedule.scene_frame=frame;memcpy(schedule.clip,clip,sizeof schedule.clip);
    ge_writeback_city_mode(order[schedule.at]);
}
void ge_schedule_submit(void)
{
    if(!schedule.running)return;
    schedule.pending_frame=schedule.scene_frame;schedule.pending_mode=order[schedule.at];
    schedule.pending_gpu_start=schedule.gpu_start;schedule.pending_gpu_end=schedule.gpu_end;
    unsigned writes[3];ge_writeback_totals(writes);schedule.write_after=writes[0];
}
/* Called at presentation, using the submitted frame's disjoint CPU scopes.
   Warmup excludes policy transitions, including the next-logic overlap.
   GPU polls are observations only: no finish fence or hardware counters. */
void ge_schedule_sample(const FpsProfileTotal *f,const FpsProfileScene *scene,unsigned observer_started)
{
    if(!schedule.running || scene->frame!=schedule.pending_frame || schedule.pending_mode!=order[schedule.at])return;
    if(++schedule.age<=SCHEDULE_WARMUP){schedule.write_before=schedule.write_after;return;}
    ScheduleBlock *b=schedule.block+schedule.at;
    if(f->frames!=1 || f->city_profile_frames!=1 || f->city_profile_errors){finish(4);return;}
    if(!schedule.reference_valid){schedule.reference=*scene;memcpy(schedule.reference_clip,schedule.clip,sizeof schedule.clip);schedule.reference_valid=1;}
    float eye2=0;
    for(unsigned k=0;k<3;k++){float d=scene->eye[k]-schedule.reference.eye[k];eye2+=d*d;}
    float dx=scene->forward_x-schedule.reference.forward_x,dz=scene->forward_z-schedule.reference.forward_z;
    float forward2=dx*dx+dz*dz;
    float view2=0;for(unsigned k=12;k<15;k++){float d=schedule.clip[k]-schedule.reference_clip[k];view2+=d*d;}
    if(view2>forward2)forward2=view2; /* include pitch, not just horizontal facing */
    if(eye2>b->eye_drift2)b->eye_drift2=eye2;
    if(forward2>b->forward_drift2)b->forward_drift2=forward2;
    /* Four units and roughly one degree of horizontal direction drift.
       Do not silently compare a new view if the player moves/is bumped. */
    if(eye2>16.f || forward2>.0004f){finish(2);return;}
    if(!b->frames){b->first_frame=scene->frame;b->scene=*scene;memcpy(b->clip,schedule.clip,sizeof b->clip);}
    b->frames++;b->last_frame=scene->frame;
    b->elapsed_us+=f->elapsed_us;b->ge_us+=f->ge_us;b->vblank_us+=f->vblank_us;
    if(f->worst_us>b->worst_us)b->worst_us=f->worst_us;
    b->ticks+=f->player_ticks;b->pedestrians+=f->ped_drawn;b->fallbacks+=f->ped_fallbacks;
    b->publications+=schedule.write_after-schedule.write_before;schedule.write_before=schedule.write_after;
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)b->cpu_us[i]+=f->cpu_us[i];
    for(unsigned i=0;i<FPS_PLAYER_PHASES;i++)b->player_us[i]+=f->player_us[i];
    for(unsigned i=0;i<FPS_RENDER_DETAILS;i++)b->render_us[i]+=f->render_detail_us[i];
    for(unsigned i=0;i<FPS_CITY_WORK;i++)b->work[i]+=f->city_work[i];
    b->gpu_start_busy+=schedule.pending_gpu_start==PSP_GE_LIST_DRAWING_DONE;
    b->gpu_end_busy+=schedule.pending_gpu_end==PSP_GE_LIST_DRAWING_DONE;
    b->gpu_start_stalled+=schedule.pending_gpu_start==PSP_GE_LIST_STALL_REACHED;
    b->gpu_end_stalled+=schedule.pending_gpu_end==PSP_GE_LIST_STALL_REACHED;
    b->gpu_missing+=schedule.pending_gpu_start<0 || schedule.pending_gpu_end<0;
    if(b->frames==SCHEDULE_SAMPLES) {
        if(!health(0)){finish(3);return;}
        schedule.age=0;
        if(++schedule.at==SCHEDULE_BLOCKS)finish(0);
    }
    unsigned cost=sceKernelGetSystemTimeLow()-observer_started;b->observer_us+=cost;
    if(cost>b->observer_max_us)b->observer_max_us=cost;
}
int ge_schedule_ready(void){return schedule.ready;}
static void values(FILE *out,const uint64_t *v,unsigned count)
{for(unsigned i=0;i<count;i++)fprintf(out,"%s%llu",i ? ",":"",(unsigned long long)v[i]);}
int ge_schedule_save(void)
{
    if(!schedule.ready)return 0;
    char path[48];SceIoStat stat;unsigned slot;
    for(slot=1;slot<1000;slot++){snprintf(path,sizeof path,"jgr_schedule_%03u.txt",slot);if(sceIoGetstat(path,&stat)<0)break;}
    FILE *out=slot<1000 ? fopen(path,"wb"):NULL;int ok=out!=NULL;
    if(out) {
        fprintf(out,"JGR_GE_SCHEDULE version=1 build=%s stage=%u\n",crash_build_id(),schedule.stage);
        fputs("METHOD order=streamed,whole,chunks,chunks,whole,streamed warmup=20 samples=60 simulation=live ME=unchanged no_gpu_wait_added=1 no_hardware_counters=1 default=chunks\n",out);
        fputs("LIMITS scene_drift_checked=1 actor_and_traffic_state_live=1 prior_list_overlaps_next_logic=1 gpu_polls_observe_not_time=1 regular_fps_excludes_probe=1 io_after_measurement=1\n",out);
        for(unsigned i=0;i<SCHEDULE_BLOCKS;i++) {
            const ScheduleBlock *b=schedule.block+i;const FpsProfileScene *s=&b->scene;
            fprintf(out,"BLOCK index=%u mode=%u frames=%u first=%u last=%u elapsed_us=%llu ge_us=%llu vblank_us=%llu worst_us=%u ticks=%u pedestrians=%u fallbacks=%u publications=%u gpu_start_busy=%u gpu_end_busy=%u gpu_start_stalled=%u gpu_end_stalled=%u gpu_missing=%u observer_us=%llu observer_max_us=%u eye_drift=%.6f forward_drift=%.6f eye=%.6f,%.6f,%.6f forward=%.6f,%.6f clip_bits=",
                i,order[i],b->frames,b->first_frame,b->last_frame,(unsigned long long)b->elapsed_us,
                (unsigned long long)b->ge_us,(unsigned long long)b->vblank_us,b->worst_us,b->ticks,b->pedestrians,b->fallbacks,b->publications,
                b->gpu_start_busy,b->gpu_end_busy,b->gpu_start_stalled,b->gpu_end_stalled,b->gpu_missing,
                (unsigned long long)b->observer_us,b->observer_max_us,sqrtf(b->eye_drift2),sqrtf(b->forward_drift2),
                s->eye[0],s->eye[1],s->eye[2],s->forward_x,s->forward_z);
            for(unsigned k=0;k<16;k++){unsigned bits;memcpy(&bits,b->clip+k,4);fprintf(out,"%s%08x",k ? ",":"",bits);}
            fputs(" cpu_us=",out);values(out,b->cpu_us,FPS_CPU_PHASES);
            fputs(" player_us=",out);values(out,b->player_us,FPS_PLAYER_PHASES);
            fputs(" render_us=",out);values(out,b->render_us,FPS_RENDER_DETAILS);
            fputs(" city_work=",out);values(out,b->work,FPS_CITY_WORK);fputc('\n',out);
        }
        fprintf(out,"END complete=%u error=%u blocks=%u\n",!schedule.error && schedule.at==SCHEDULE_BLOCKS,schedule.error,schedule.at);
        if(fflush(out) || ferror(out))ok=0;
        if(fclose(out))ok=0;
    }
    if(sceIoSync("ms0:",0)<0)ok=0;
    schedule.saved=ok ? 1:2;schedule.slot=slot;schedule.ready=0;return ok;
}
void ge_schedule_status(char *out,unsigned bytes)
{
    if(schedule.running)snprintf(out,bytes,"SCHEDULE %u/6 - HOLD STILL",schedule.at+1);
    else if(schedule.requested)snprintf(out,bytes,"SCHEDULE WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"SCHEDULE %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: SCHEDULE COMPARISON");
}
#endif
