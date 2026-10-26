#if JGR_GPU_REPLAY
typedef struct {
    unsigned frame,ticks,overlap_ticks,present_us,logic_us,submit_us,overlap_logic_us,ge_wait_us,vblank_us;
    unsigned gpu_begin_us,gpu_tail_us,gpu_finish_us,gpu_valid,fence_begin_us;
    unsigned generation,stage;float player[3],eye[3],forward[3];
} ReplayLive;
static ReplayLive replay_live[GPU_REPLAY_LIVE];
static unsigned replay_live_count,replay_live_next,replay_requested,replay_last_slot,replay_last_ok,replay_last_error;
static MeProfile replay_after_me;
static AudioMeProfile replay_after_audio;
typedef char ReplayRuntimeBudget[(sizeof replay_live+sizeof(ReplayLive)+4096<24u*1024u)?1:-1];
static void replay_button(void){if(!gfx_replay_busy())replay_requested=1;}
static int replay_physical_cancel(void)
{
    SceCtrlData pad={0};
    return !running || power_sleeping || power_resumed || sceCtrlPeekBufferPositive(&pad,1)<=0 ||
        (pad.Buttons&(PSP_CTRL_HOME|PSP_CTRL_START));
}
static void replay_live_record(const Level *l,const SpikeDetail *d)
{
    const GfxFrameSample *g=&d->timing;
    ReplayLive *r=replay_live+replay_live_next;
    *r=(ReplayLive){.frame=d->frame.frame,.ticks=d->frame.player_ticks,.overlap_ticks=l->pl.logic_tick-d->tick,
        .present_us=g->present_us,.logic_us=g->logic_us,.submit_us=g->submit_us,.overlap_logic_us=g->overlap_logic_us,
        .ge_wait_us=g->ge_us,.vblank_us=g->vblank_us,.gpu_begin_us=g->gpu_list_begin_us,.gpu_tail_us=g->gpu_tail_us,
        .gpu_finish_us=g->gpu_finish_us,.gpu_valid=g->gpu_finish_seen,.fence_begin_us=g->gpu_fence_begin_us,
        .generation=d->frame.generation,.stage=d->frame.stage};
    memcpy(r->player,d->frame.player,12);memcpy(r->eye,d->frame.eye,12);memcpy(r->forward,d->forward,12);
    replay_live_next=(replay_live_next+1)%GPU_REPLAY_LIVE;
    if(replay_live_count<GPU_REPLAY_LIVE)replay_live_count++;
}
static int replay_live_still(const SpikeDetail *d)
{
    if(replay_live_count!=GPU_REPLAY_LIVE)return 0;
    for(unsigned i=0;i<GPU_REPLAY_LIVE;i++) {
        const ReplayLive *r=replay_live+i;float eye=0,player=0,dot=0;
        if(r->generation!=d->frame.generation || r->stage!=(unsigned)d->frame.stage || !r->gpu_valid)return 0;
        for(unsigned k=0;k<3;k++) {
            float e=r->eye[k]-d->frame.eye[k],p=r->player[k]-d->frame.player[k];
            eye+=e*e;player+=p*p;dot+=r->forward[k]*d->forward[k];
        }
        if(eye>1.f || player>1.f || dot<.9998f)return 0;
    }
    return 1;
}
static int replay_save(Level *l,const SpikeDetail *d,int valid)
{
    valid=valid && replay_live_still(d);
    me_profile_snapshot(&replay_after_me);audio_me_profile_read(&replay_after_audio);
    valid=valid && replay_after_me.available && replay_after_audio.enabled &&
        replay_after_me.stops==d->me.stops && replay_after_audio.timeouts==d->audio.timeouts &&
        replay_after_audio.fallbacks==d->audio.fallbacks && !replay_after_audio.quarantined;
    unsigned result=gfx_replay_result();
    audio_pause_music(1);hang_mark(HANG_DIAGNOSTIC);npcs_view_finish();traffic_me_service();
    char report[48],shot[48];SceIoStat stat;unsigned slot;
    for(slot=1;slot<1000;slot++) {
        snprintf(report,sizeof report,"jgr_replay_%03u.txt",slot);snprintf(shot,sizeof shot,"jgr_replay_%03u.raw",slot);
        if(sceIoGetstat(report,&stat)<0 && sceIoGetstat(shot,&stat)<0)break;
    }
    int shot_result=slot<1000 ? render_bench_dump(shot):-1;
    FILE *out=slot<1000 ? fopen(report,"wb"):NULL;int ok=out!=NULL;
    if(out) {
        setvbuf(out,spike_text_buffer,_IOFBF,sizeof spike_text_buffer);
        fprintf(out,"JGR_GPU_REPLAY version=1 build=%s slot=%u valid_context=%d rounds=%u samples=%u baseline=%u\n",
            crash_build_id(),slot,valid,GPU_REPLAY_ROUNDS,GPU_REPLAY_SAMPLES,replay_live_count);
        fprintf(out,"METHOD normal_frame_retained=1 prepared_list_replay=1 simulation_during_replay=0 cpu_command_build_during_replay=0 audio_unchanged_during_measurement=1 native_material_path=1 prior_depth_and_order_retained=1 image_check=byte_exact_visible_colour full_frame_prime_before_each_prefix=1 order=forward_reverse io_after_measurement=1\n");
        fprintf(out,"LIMITS replay_times_include_queue_and_wakeup_latency=1 replay_cache_history_differs_from_live=1 existing_background_workers_may_finish=1 prefixes_are_cumulative=1 neighbouring_prefix_deltas_are_estimates=1 replay_fps_is_not_gameplay_fps=1 draw_kind_2_is_CALL_not_primitive_count=1 unknown_materials_are_unannotated=1 normal_captured_frame_contains_NOP_markers=1\n");
        fprintf(out,"VIEW frame=%u tick=%u overlap_tick=%u stage=%d zone=%d stage_bank=%08x player=%.9g,%.9g,%.9g eye=%.9g,%.9g,%.9g forward=%.9g,%.9g,%.9g\n",
            d->frame.frame,d->tick,l->pl.logic_tick,d->frame.stage,d->frame.zone,(unsigned)(uintptr_t)l->st.base,
            d->frame.player[0],d->frame.player[1],d->frame.player[2],d->frame.eye[0],d->frame.eye[1],d->frame.eye[2],d->forward[0],d->forward[1],d->forward[2]);
        fprintf(out,"HEALTH me=%d audio=%d stops=%u audio_timeouts=%u audio_fallbacks=%u quarantined=%u cpu_mhz=%d bus_mhz=%d\n",
            d->me.available,d->audio.enabled,d->me.stops,d->audio.timeouts,d->audio.fallbacks,d->audio.quarantined,
            scePowerGetCpuClockFrequencyInt(),scePowerGetBusClockFrequencyInt());
        fprintf(out,"HEALTH_AFTER me=%d audio=%d stops=%u audio_timeouts=%u audio_fallbacks=%u quarantined=%u\n",
            replay_after_me.available,replay_after_audio.enabled,replay_after_me.stops,replay_after_audio.timeouts,
            replay_after_audio.fallbacks,replay_after_audio.quarantined);
        fprintf(out,"SCREENSHOT path=%s result=%d width=480 height=272 stride=512 format=RGBA8888\n",shot,shot_result);
        gfx_replay_dump(out);
        for(unsigned i=0;i<replay_live_count;i++) {
            const ReplayLive *r=replay_live+(replay_live_count==GPU_REPLAY_LIVE ? (replay_live_next+i)%GPU_REPLAY_LIVE:i);
            fprintf(out,"LIVE frame=%u ticks=%u overlap_ticks=%u present_us=%u logic_us=%u submit_us=%u overlap_logic_us=%u ge_wait_us=%u vblank_us=%u gpu_begin_us=%u gpu_tail_us=%u gpu_finish_us=%u gpu_valid=%u fence_begin_us=%u generation=%u stage=%u player=%.9g,%.9g,%.9g eye=%.9g,%.9g,%.9g forward=%.9g,%.9g,%.9g\n",
                r->frame,r->ticks,r->overlap_ticks,r->present_us,r->logic_us,r->submit_us,r->overlap_logic_us,r->ge_wait_us,r->vblank_us,
                r->gpu_begin_us,r->gpu_tail_us,r->gpu_finish_us,r->gpu_valid,r->fence_begin_us,r->generation,r->stage,
                r->player[0],r->player[1],r->player[2],r->eye[0],r->eye[1],r->eye[2],r->forward[0],r->forward[1],r->forward[2]);
        }
        if(l->loaded && l->st.h && d->frame.generation==spike_generation)stage_dump_frame(&l->st,out);
        fprintf(out,"END complete=1 benchmark_valid=%u\n",valid && !result);
        if(fflush(out) || ferror(out))ok=0;
        if(fclose(out))ok=0;
    }
    if(shot_result!=512*272*4 || sceIoSync("ms0:",0)<0)ok=0;
    replay_last_slot=slot;replay_last_ok=ok && valid && !result;replay_last_error=result;
    runtime_log("GPU_REPLAY saved=%d valid=%d error=%u report=%s shot=%s\n",ok,valid && !result,result,report,shot);
    runtime_log_flush();sceIoSync("ms0:",0);audio_pause_music(0);
    replay_requested=replay_live_count=replay_live_next=0;gfx_replay_ack();
    spike_capture_init(&spike_capture,1);spike_pending=(SpikeDetail){0};
    gfx_note_resume(sceKernelGetSystemTimeLow());return 2;
}
static int replay_control(Level *l,const SpikeDetail *d,int valid)
{
    if(gfx_replay_ready())return replay_save(l,d,valid);
    if(!valid){replay_live_count=replay_live_next=replay_requested=0;return 0;}
    if(!gfx_replay_busy())replay_live_record(l,d);
    if(replay_requested && replay_live_still(d) && !gfx_replay_busy()) {
        replay_requested=0;gfx_replay_cancel_hook(replay_physical_cancel);gfx_replay_arm();
    }
    return 0;
}
#endif
