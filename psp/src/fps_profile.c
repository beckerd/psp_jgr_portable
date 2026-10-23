#include "fps_profile.h"
#if JGR_FPS_LOGGING
typedef struct {unsigned stage,wait_us,render_wait_us,jobs,fallbacks;} FpsProfileFrame;
static struct {
    FpsProfileTotal total[FPS_PROFILE_STAGES];
    FpsProfileWindow windows[FPS_PROFILE_WINDOWS],current;
    FpsProfileFrame frame,pending;
    uint32_t previous_time;
    unsigned previous_stage,serial;
} profile;
typedef char FpsProfileBudget[(sizeof profile+64<=FPS_PROFILE_BYTES)?1:-1];
static void seal(void)
{
    if(!profile.current.total.frames)return;
    profile.current.serial=++profile.serial;
    profile.windows[(profile.serial-1)%FPS_PROFILE_WINDOWS]=profile.current;
    profile.current=(FpsProfileWindow){0};
}
void fps_profile_break(void)
{
    seal();profile.previous_stage=0;
    profile.frame=profile.pending=(FpsProfileFrame){0};
}
void fps_profile_gameplay(unsigned stage,int active)
{
    if(!active || !stage || stage>=FPS_PROFILE_STAGES){fps_profile_break();return;}
    profile.frame=(FpsProfileFrame){.stage=stage};
}
void fps_profile_work(unsigned wait,unsigned render_wait,unsigned jobs,unsigned fallbacks)
{
    profile.frame.wait_us=wait;profile.frame.render_wait_us=render_wait;
    profile.frame.jobs=jobs;profile.frame.fallbacks=fallbacks;
}
void fps_profile_submit(void)
{profile.pending=profile.frame;profile.frame=(FpsProfileFrame){0};}
static void add(FpsProfileTotal *t,unsigned elapsed,unsigned ge,unsigned vblank,const FpsProfileFrame *f)
{
    t->frames++;t->elapsed_us+=elapsed;t->ge_us+=ge;t->vblank_us+=vblank;
    t->ped_wait_us+=f->wait_us;t->render_wait_us+=f->render_wait_us;
    t->ped_jobs+=f->jobs;t->ped_fallbacks+=f->fallbacks;
    if(elapsed>t->worst_us)t->worst_us=elapsed;
    t->over_50ms+=elapsed>50000u;t->over_100ms+=elapsed>100000u;
}
void fps_profile_present(uint32_t now,unsigned ge,unsigned vblank)
{
    const FpsProfileFrame *f=&profile.pending;
    unsigned elapsed=now-profile.previous_time;
    if(f->stage && f->stage==profile.previous_stage && elapsed) {
        add(profile.total,elapsed,ge,vblank,f);
        add(profile.total+f->stage,elapsed,ge,vblank,f);
        profile.current.stage=f->stage;
        add(&profile.current.total,elapsed,ge,vblank,f);
        if(profile.current.total.frames==60)seal();
    } else seal();
    profile.previous_time=now;profile.previous_stage=f->stage;
    profile.pending=(FpsProfileFrame){0};
}
void fps_profile_total(unsigned stage,FpsProfileTotal *out)
{*out=stage<FPS_PROFILE_STAGES ? profile.total[stage]:(FpsProfileTotal){0};}
unsigned fps_profile_window_count(void){return profile.serial;}
int fps_profile_window(unsigned serial,FpsProfileWindow *out)
{
    if(!serial || serial>profile.serial || profile.serial-serial>=FPS_PROFILE_WINDOWS)return 0;
    *out=profile.windows[(serial-1)%FPS_PROFILE_WINDOWS];return 1;
}
#endif
