/* Invoked only by safe log checkpoints. Gameplay only updates numeric RAM
   counters; neither formatting nor Memory Stick I/O happens per window. */
#if JGR_FPS_LOGGING
static void runtime_fps_line(const char *kind,const char *reason,unsigned stage,unsigned serial,const FpsProfileTotal *t)
{
    double fps=t->elapsed_us ? (double)t->frames*1000000./t->elapsed_us:0;
    double per_frame=t->frames ? .001/t->frames:0;
    runtime_log("FPS_%s reason=%s stage=%u serial=%u frames=%u elapsed_us=%llu fps=%.3f frame_ms=%.3f worst_ms=%.3f over_50ms=%u over_100ms=%u ge_wait_ms=%.3f vblank_ms=%.3f ped_wait_ms=%.3f render_wait_ms=%.3f ped_jobs=%u ped_fallbacks=%u\n",
        kind,reason,stage,serial,t->frames,(unsigned long long)t->elapsed_us,fps,t->elapsed_us*per_frame,t->worst_us*.001,
        t->over_50ms,t->over_100ms,t->ge_us*per_frame,t->vblank_us*per_frame,t->ped_wait_us*per_frame,
        t->render_wait_us*per_frame,t->ped_jobs,t->ped_fallbacks);
}
#endif
static void runtime_fps_dump(const char *reason)
{
#if JGR_FPS_LOGGING
    static unsigned dumped_frames,dumped_serial;
    FpsProfileTotal t;fps_profile_total(0,&t);
    if(t.frames==dumped_frames)return;
    unsigned count=fps_profile_window_count(),first=count>FPS_PROFILE_WINDOWS ? count-FPS_PROFILE_WINDOWS+1:1;
    unsigned omitted=first>dumped_serial+1 ? first-dumped_serial-1:0;
    runtime_log("FPS_CAPTURE reason=%s cumulative=1 stage0=all_gameplay windows=%u omitted_windows=%u boundary_intervals_excluded=1 render_wait_subset_of_ped_wait=1\n",reason,count,omitted);
    for(unsigned stage=0;stage<FPS_PROFILE_STAGES;stage++) {
        fps_profile_total(stage,&t);if(t.frames)runtime_fps_line("SUMMARY",reason,stage,count,&t);
    }
    if(first<=dumped_serial)first=dumped_serial+1;
    for(unsigned serial=first;serial<=count;serial++) {
        FpsProfileWindow w;if(fps_profile_window(serial,&w))runtime_fps_line("WINDOW",reason,w.stage,serial,&w.total);
    }
    fps_profile_total(0,&t);dumped_frames=t.frames;dumped_serial=count;
#else
    (void)reason;
#endif
}
