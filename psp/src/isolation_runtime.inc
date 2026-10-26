/* Completed-frame collection; CPU time belongs to submitted frame N,
   presentation also overlaps N+1 logic. No disk I/O during the sweep. */
#include "render_isolation.h"
#include "rival_probe.h"
#include "traffic_draw_profile.h"
#if JGR_RENDER_ISOLATION
typedef struct {
    unsigned frame,ticks,overlap_ticks,present_us,logic_us,submit_us,overlap_logic_us;
    unsigned ge_wait_us,vblank_us,gpu_begin_us,gpu_tail_us,gpu_finish_us,gpu_valid,fence_begin_us;
    unsigned player_us,traffic_us,contacts_us;
} IsolationSample;
typedef struct {
    uint64_t cpu[FPS_CPU_PHASES],player[FPS_PLAYER_PHASES],props[FPS_PROP_PHASES],actor[8];
    uint64_t ped_wait,render_wait,traffic_wait,stage_tris,stage_draws,ped_drawn;
    unsigned count,first_frame,last_frame,max_list,input_buttons,stage,zone,npcs,vehicles;
    float player_start[3],eye_start[3],forward_start[3],player_drift,eye_drift,angle_drift;
} IsolationWindow;
static RenderIsolation isolation_run;
static IsolationWindow isolation_windows[ISO_WINDOWS];
static IsolationSample isolation_samples[ISO_WINDOWS][ISO_SAMPLES];
#if JGR_TRAFFIC_TEST
typedef struct {TrafficDrawProbe probe;TrafficDrawProfile work;} TrafficTestSample;
static TrafficTestSample traffic_samples[ISO_WINDOWS][ISO_SAMPLES];
static float traffic_test_player[3],traffic_test_eye[3],traffic_test_forward[3];
typedef char TrafficTestBudget[(sizeof isolation_run+sizeof isolation_windows+sizeof isolation_samples+
    sizeof traffic_samples+4096<=ISO_BUDGET_BYTES)?1:-1];
#endif
#if JGR_RIVAL_TEST
static RivalProbeFrame rival_samples[ISO_WINDOWS][ISO_SAMPLES];
typedef char RivalProbeBudget[(sizeof isolation_run+sizeof isolation_windows+sizeof isolation_samples+
    sizeof rival_samples+sizeof(CitySubmissionWindow)*ISO_WINDOWS+4096<=ISO_BUDGET_BYTES)?1:-1];
#endif
static unsigned isolation_stop_requested,isolation_last_slot,isolation_last_ok;
#if JGR_GPU_FOCUS
typedef struct {
    uint64_t calls[GPU_FOCUS_COUNT],bytes[GPU_FOCUS_COUNT],visits[GPU_FOCUS_COUNT];
    uint64_t eligible,triangles,disabled;
    unsigned frames,min_calls[GPU_FOCUS_COUNT],max_calls[GPU_FOCUS_COUNT];
} GpuFocusWindow;
static GpuFocusWindow gpu_focus_windows[ISO_WINDOWS];
#endif
#if JGR_CITY_SUBMISSION
static CitySubmissionWindow city_submission_windows[ISO_WINDOWS];
static float city_submission_player[3],city_submission_eye[3],city_submission_forward[3];
typedef char CitySubmissionBudget[(sizeof isolation_run+sizeof isolation_windows+sizeof isolation_samples+
    sizeof city_submission_windows+4096<=ISO_BUDGET_BYTES)?1:-1];
#endif
typedef char IsolationBudget[(sizeof isolation_run+sizeof isolation_windows+sizeof isolation_samples+128<=ISO_BUDGET_BYTES)?1:-1];
#if JGR_CITY_HYPOTHESES
static CityHypothesisWindow city_hypothesis_windows[ISO_WINDOWS];
static CityHypothesisSample city_hypothesis_samples[ISO_WINDOWS][ISO_SAMPLES];
typedef char CityHypothesisBudget[(sizeof isolation_run+sizeof isolation_windows+sizeof isolation_samples+
    sizeof city_submission_windows+sizeof city_hypothesis_windows+sizeof city_hypothesis_samples+4096<=ISO_BUDGET_BYTES)?1:-1];
#endif
#if JGR_GPU_FOCUS
typedef char GpuFocusBudget[(sizeof isolation_run+sizeof isolation_windows+sizeof isolation_samples+
    sizeof city_submission_windows+sizeof gpu_focus_windows+4096<=ISO_BUDGET_BYTES)?1:-1];
#endif
static void isolation_button(void)
{if(isolation_run.active)isolation_stop_requested=1;else isolation_request(&isolation_run);}
static float isolation_distance(const float *a,const float *b)
{float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return sqrtf(x*x+y*y+z*z);}
static void isolation_record(const SpikeDetail *d,unsigned overlap_tick)
{
    IsolationWindow *w=isolation_windows+isolation_run.window;
    const SpikeFrame *f=&d->frame;const GfxFrameSample *g=&d->timing;
    if(!w->count) {
        w->first_frame=f->frame;w->stage=f->stage;w->zone=f->zone;w->npcs=d->npcs;w->vehicles=d->vehicles;
        memcpy(w->player_start,f->player,12);memcpy(w->eye_start,f->eye,12);memcpy(w->forward_start,d->forward,12);
    }
    w->last_frame=f->frame;w->input_buttons|=d->buttons|d->overlap_buttons|d->latest_buttons;
    if(g->list_bytes>w->max_list)w->max_list=g->list_bytes;
    w->player_drift=fmaxf(w->player_drift,isolation_distance(w->player_start,f->player));
    w->eye_drift=fmaxf(w->eye_drift,isolation_distance(w->eye_start,f->eye));
    float dot=0,a=0,b=0;
    for(unsigned k=0;k<3;k++){dot+=w->forward_start[k]*d->forward[k];a+=w->forward_start[k]*w->forward_start[k];b+=d->forward[k]*d->forward[k];}
    if(a>0 && b>0)w->angle_drift=fmaxf(w->angle_drift,acosf(fmaxf(-1.f,fminf(1.f,dot/sqrtf(a*b))))*57.2957795f);
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)w->cpu[i]+=f->cpu_us[i];
    for(unsigned i=0;i<FPS_PLAYER_PHASES;i++)w->player[i]+=f->player_us[i];
    for(unsigned i=0;i<FPS_PROP_PHASES;i++)w->props[i]+=f->prop_us[i];
    for(unsigned i=0;i<8;i++)w->actor[i]+=d->actor_me[i];
    w->ped_wait+=f->ped_wait_us;w->render_wait+=f->render_wait_us;w->traffic_wait+=f->traffic_wait_us;
    w->stage_tris+=f->stage_tris;w->stage_draws+=f->stage_draws;w->ped_drawn+=d->native_peds.actors;
#if JGR_RIVAL_TEST
    rival_samples[isolation_run.window][w->count]=d->rivals;
#endif
#if JGR_TRAFFIC_TEST
    traffic_samples[isolation_run.window][w->count]=(TrafficTestSample){d->traffic_probe,d->traffic_draw};
#endif
    isolation_samples[isolation_run.window][w->count++]=(IsolationSample){
        .frame=f->frame,.ticks=f->player_ticks,.overlap_ticks=overlap_tick-d->tick,
        .present_us=g->present_us,.logic_us=g->logic_us,.submit_us=g->submit_us,.overlap_logic_us=g->overlap_logic_us,
        .ge_wait_us=g->ge_us,.vblank_us=g->vblank_us,.gpu_begin_us=g->gpu_list_begin_us,.gpu_tail_us=g->gpu_tail_us,
        .gpu_finish_us=g->gpu_finish_us,.gpu_valid=g->gpu_finish_seen,.fence_begin_us=g->gpu_fence_begin_us,
        .player_us=f->cpu_us[FPS_CPU_LOGIC+LOGIC_PLAYER],.traffic_us=f->player_us[FPS_PLAYER_TRAFFIC],
        .contacts_us=f->player_us[FPS_PLAYER_VEHICLE_CONTACTS]};
}
static void isolation_words(FILE *out,const char *tag,unsigned window,const uint64_t *values,unsigned count)
{
    fprintf(out,"%s window=%u",tag,window);
    for(unsigned i=0;i<count;i++)fprintf(out," v%u=%llu",i,(unsigned long long)values[i]);
    fputc('\n',out);
}
#if JGR_CITY_HUNT
#include "city_hunt_runtime.inc"
#else
static void isolation_configure(Level *l)
{
    unsigned mode=isolation_mask(isolation_run.window);
#if JGR_CITY_SUBMISSION
    stage_city_submit_select(&l->st,mode);
#if JGR_CITY_HYPOTHESES
    stage_city_profile_select(mode);
#endif
#else
    (void)l;
#endif
    rival_probe_select(mode);
    traffic_draw_probe_select(mode);
    gfx_raster_probe(1,mode);
#if JGR_CITY_SUBMISSION || JGR_TRAFFIC_TEST
    gfx_raster_tag(isolation_run.window+1);
#endif
}
static int isolation_save(Level *l,const SpikeDetail *d,const char *reason)
{
#if JGR_CITY_SUBMISSION
    stage_city_submit_select(NULL,0);
#if JGR_CITY_HYPOTHESES
    stage_city_profile_select(0);
#endif
#else
    (void)l;
#endif
    rival_probe_select(0);
    traffic_draw_probe_select(0);
    /* Same safe-point I/O protocol as manual capture, after measurement. */
    audio_pause_music(1);hang_mark(HANG_DIAGNOSTIC);npcs_view_finish();traffic_me_service();
    char report[48],shot[48];SceIoStat stat;unsigned slot;
    for(slot=1;slot<1000;slot++) {
        snprintf(report,sizeof report,JGR_TRAFFIC_TEST ? "jgr_traffic_%03u.txt":JGR_RIVAL_TEST ? "jgr_rivals_%03u.txt":JGR_GPU_FOCUS ? "jgr_gpu_%03u.txt":JGR_CITY_HYPOTHESES ? "jgr_citycpu_%03u.txt":JGR_CITY_SUBMISSION ? "jgr_citysubmit_%03u.txt":"jgr_isolation_%03u.txt",slot);
        snprintf(shot,sizeof shot,JGR_TRAFFIC_TEST ? "jgr_traffic_%03u.raw":JGR_RIVAL_TEST ? "jgr_rivals_%03u.raw":JGR_GPU_FOCUS ? "jgr_gpu_%03u.raw":JGR_CITY_HYPOTHESES ? "jgr_citycpu_%03u.raw":JGR_CITY_SUBMISSION ? "jgr_citysubmit_%03u.raw":"jgr_isolation_%03u.raw",slot);
        if(sceIoGetstat(report,&stat)<0 && sceIoGetstat(shot,&stat)<0)break;
    }
    int shot_result=slot<1000 ? render_bench_dump(shot):-1;
    FILE *out=slot<1000 ? fopen(report,"wb"):NULL;int ok=out!=NULL,error=out ? 0:errno;
    if(out) {
        setvbuf(out,spike_text_buffer,_IOFBF,sizeof spike_text_buffer);
        fprintf(out,JGR_TRAFFIC_TEST ? "JGR_TRAFFIC_TEST version=1 build=%s slot=%u reason=%s completed=%u windows=%u settle=%u samples=%u\n":JGR_RIVAL_TEST ? "JGR_RIVAL_TEST version=1 build=%s slot=%u reason=%s completed=%u windows=%u settle=%u samples=%u\n":JGR_GPU_FOCUS ? "JGR_GPU_FOCUS version=1 build=%s slot=%u reason=%s completed=%u windows=%u settle=%u samples=%u\n":
            JGR_CITY_HYPOTHESES ? "JGR_CITY_HYPOTHESES version=1 build=%s slot=%u reason=%s completed=%u windows=%u settle=%u samples=%u\n":
            JGR_CITY_SUBMISSION ? "JGR_CITY_SUBMISSION version=1 build=%s slot=%u reason=%s completed=%u windows=%u settle=%u samples=%u\n":
            "JGR_RENDER_ISOLATION version=1 build=%s slot=%u reason=%s completed=%u windows=%u settle=%u samples=%u\n",
            crash_build_id(),slot,reason,isolation_run.completed,ISO_WINDOWS,ISO_SETTLE,ISO_SAMPLES);
#if JGR_TRAFFIC_TEST
        fprintf(out,"METHOD suppression=traffic_render_bypass target=moving_vehicles cpu_pose_and_submission=skipped simulation=live_30hz collisions=retained me_paths=unchanged catchup=unchanged vsync=unchanged order=normal_off_normal_twice\n");
        fprintf(out,"LIMITS parked_vehicles_retained=1 traffic_occlusion_proxies_retained=1 depth_writes_removed=1 later_overdraw_can_change=1 dynamic_scene_not_frozen=1 gpu_span_includes_cpu_feed_stalls=1 finish_callback_latency_included=1 fine_timers=0\n");
#elif JGR_RIVAL_TEST
        fprintf(out,"METHOD suppression=rival_command_packets target=encounter_mode1_kind18_20 cpu_preparation=retained me_paths=unchanged simulation=live_30hz catchup=unchanged vsync=unchanged order=forward_reverse_interleaved_baselines call_publication=retained\n");
        fprintf(out,"LIMITS fallback_keeps_bone_material_commands=1 fallback_frames_not_full_packet_comparison=1 rival_effects_retained=1 dynamic_scene_not_frozen=1 gpu_span_includes_cpu_feed_stalls=1 finish_callback_latency_included=1 fine_timers=0\n");
#elif JGR_GPU_FOCUS
        fprintf(out,"METHOD suppression=gpu_focus cpu_geometry=retained opaque_texture_mode=256 effect_masks=scissor_1x1 me_paths=unchanged simulation=live_30hz catchup=unchanged vsync=unchanged order=forward_reverse_interleaved_baselines\n");
        fprintf(out,"LIMITS opaque_material_adapter_matched_windows=1 native_control_mode=32768 opaque_texture_mode_retains_depth=1 alpha_water_untextured_retained=1 pixel_masks_change_depth=1 gpu_span_includes_cpu_feed_stalls=1 finish_callback_latency_included=1 dynamic_scene_not_frozen=1 fine_timers=0\n");
        fprintf(out,"GPU_GROUP_FIELDS pickups player_skate_fire_splash spray_mist_bubble world_graffiti floating_arrows actor_tags_counters\n");
#elif JGR_CITY_HYPOTHESES
        fprintf(out,"METHOD suppression=none hypotheses=selective_cpu_scopes rendering=unchanged preparation=retained me_paths=unchanged simulation=live_30hz catchup=unchanged vsync=unchanged order=forward_reverse_interleaved_baselines\n");
        fprintf(out,"LIMITS cpu_scopes_include_preemption_and_contention=1 timer_overhead_measured_against_baselines=1 calibration_not_exact_deduction=1 geometry_includes_clip_checks_and_output_construction=1 cached_material_and_submit_combined=1 no_per_triangle_timers=1\n");
        fprintf(out,"HYP_PHASE_FIELDS setup source frustum occlusion traversal material geometry indices submission instance\n");
#define CITY_HYP_NAME(name) #name " "
        fprintf(out,"HYP_WORK_FIELDS " CITY_HYP_WORK(CITY_HYP_NAME) "\n");
#undef CITY_HYP_NAME
#elif JGR_CITY_SUBMISSION
        fprintf(out,"METHOD suppression=city_submission_comparison preparation=retained actor_occlusion=retained me_paths=unchanged simulation=live_30hz catchup=unchanged vsync=unchanged order=forward_reverse_interleaved_baselines pixel_mode=scissor_1x1 bypass_mode=no_city_material_or_geometry_submission\n");
        fprintf(out,"LIMITS gpu_span_includes_cpu_feed_stalls=1 finish_callback_latency_included=1 depth_occlusion_changes=1 dynamic_scene_not_frozen=1 fine_timers=0 bypass_includes_CPU_and_GE_savings=1 admission_hash_overhead_all_modes=1\n");
#else
        fprintf(out,"METHOD suppression=scissor_1x1 cpu_preparation=unchanged me_paths=unchanged simulation=live_30hz catchup=unchanged vsync=unchanged order=forward_reverse_interleaved_baselines\n");
        fprintf(out,"LIMITS gpu_span_includes_cpu_feed_stalls=1 finish_callback_latency_included=1 geometry_work_retained=1 depth_occlusion_changes=1 dynamic_scene_not_frozen=1 fine_timers=0\n");
#endif
        fprintf(out,"CPU_FIELDS logic_other player rivals npcs mission cans gangs draw_other sky city props actors effects hud tags city_prepare ped_proxies ped_occlusion pose_prepare ped_queue npc_draw ped_submit\n");
        fprintf(out,"PLAYER_FIELDS remainder npc_wait world traffic prop_contacts vehicle_contacts camera audio\n");
        fprintf(out,"PROP_FIELDS remainder placed traffic doors_barriers other_scenery combat\n");
        fprintf(out,"ACTOR_FIELDS queued drawn culled late unavailable prepare_us submit_us drain_us\n");
        fprintf(out,"SCREENSHOT path=%s result=%d width=480 height=272 stride=512 format=RGBA8888 frame=%u mask=%u\n",shot,shot_result,d->frame.frame,d->timing.probe_mask);
        fprintf(out,"HEALTH me=%d audio=%d stops=%u audio_timeouts=%u audio_fallbacks=%u quarantined=%u cpu_mhz=%d bus_mhz=%d\n",
            d->me.available,d->audio.enabled,d->me.stops,d->audio.timeouts,d->audio.fallbacks,d->audio.quarantined,
            scePowerGetCpuClockFrequencyInt(),scePowerGetBusClockFrequencyInt());
        for(unsigned i=0;i<ISO_WINDOWS;i++) {
            const IsolationWindow *w=isolation_windows+i;if(!w->count)continue;
            fprintf(out,"WINDOW index=%u round=%u mask=%u name=%s frames=%u first=%u last=%u stage=%u zone=%u npcs=%u vehicles=%u max_list=%u buttons=%x player=%.9g,%.9g,%.9g eye=%.9g,%.9g,%.9g forward=%.9g,%.9g,%.9g player_drift=%.6f eye_drift=%.6f angle_drift=%.6f ped_wait_us=%llu render_wait_us=%llu traffic_wait_us=%llu stage_triangles=%llu stage_draws=%llu ped_drawn=%llu\n",
                i,i/ISO_WINDOWS_PER_ROUND,isolation_mask(i),isolation_name(isolation_mask(i)),w->count,w->first_frame,w->last_frame,w->stage,w->zone,w->npcs,w->vehicles,w->max_list,w->input_buttons,
                w->player_start[0],w->player_start[1],w->player_start[2],w->eye_start[0],w->eye_start[1],w->eye_start[2],w->forward_start[0],w->forward_start[1],w->forward_start[2],w->player_drift,w->eye_drift,w->angle_drift,
                (unsigned long long)w->ped_wait,(unsigned long long)w->render_wait,(unsigned long long)w->traffic_wait,(unsigned long long)w->stage_tris,(unsigned long long)w->stage_draws,(unsigned long long)w->ped_drawn);
            isolation_words(out,"CPU_US",i,w->cpu,FPS_CPU_PHASES);isolation_words(out,"PLAYER_US",i,w->player,FPS_PLAYER_PHASES);
            isolation_words(out,"PROP_US",i,w->props,FPS_PROP_PHASES);isolation_words(out,"ACTOR",i,w->actor,8);
#if JGR_CITY_SUBMISSION
            const CitySubmissionWindow *c=city_submission_windows+i;
            fprintf(out,"CITY_SUBMIT window=%u frames=%u entries=%llu objects=%llu batches=%llu triangles=%llu signature=%08x changed=%u\n",
                i,c->frames,(unsigned long long)c->entries,(unsigned long long)c->objects,
                (unsigned long long)c->batches,(unsigned long long)c->triangles,c->signature,c->changed);
#endif
#if JGR_GPU_FOCUS
            const GpuFocusWindow *g=gpu_focus_windows+i;
            fprintf(out,"GPU_TEXTURE window=%u frames=%u eligible=%llu triangles=%llu disabled=%llu\n",i,g->frames,
                (unsigned long long)g->eligible,(unsigned long long)g->triangles,(unsigned long long)g->disabled);
            for(unsigned j=0;j<GPU_FOCUS_COUNT;j++)fprintf(out,"GPU_GROUP window=%u group=%u calls=%llu bytes=%llu visits=%llu min_calls=%u max_calls=%u\n",i,j,
                (unsigned long long)g->calls[j],(unsigned long long)g->bytes[j],(unsigned long long)g->visits[j],g->min_calls[j],g->max_calls[j]);
#endif
#if JGR_CITY_HYPOTHESES
            const CityHypothesisWindow *h=city_hypothesis_windows+i;
            fprintf(out,"CITY_HYP window=%u enabled_frames=%llu prepare_us=%llu draw_us=%llu reads=%llu errors=%llu calibration_steps=%u calibration_us=%u\n",
                i,(unsigned long long)h->enabled_frames,(unsigned long long)h->prepare_us,(unsigned long long)h->draw_us,
                (unsigned long long)h->clock_reads,(unsigned long long)h->errors,h->calibration_steps,h->calibration_us);
            isolation_words(out,"HYP_PHASE_US",i,h->phase,CITY_PHASE_COUNT);
            isolation_words(out,"HYP_PHASE_CALLS",i,h->calls,CITY_PHASE_COUNT);
            isolation_words(out,"HYP_WORK",i,h->work,CITY_HYP_WORK_COUNT);
#endif
            for(unsigned k=0;k<w->count;k++) {
                const IsolationSample *s=isolation_samples[i]+k;
                fprintf(out,"SAMPLE window=%u",i);
                SPIKE_WORDS(out,"","frame ticks overlap_ticks present_us logic_us submit_us overlap_logic_us ge_wait_us vblank_us gpu_begin_us gpu_tail_us gpu_finish_us gpu_valid fence_begin_us player_us traffic_us contacts_us",*s);
#if JGR_TRAFFIC_TEST
                const TrafficTestSample *t=&traffic_samples[i][k];
                fprintf(out,"TRAFFIC_FRAME window=%u frame=%u",i,s->frame);
                SPIKE_WORDS(out,"","mode calls skipped world_tick active submitted_calls",t->probe);
                fprintf(out,"TRAFFIC_WORK window=%u frame=%u",i,s->frame);
                SPIKE_WORDS(out,"","frames candidates source_rejected frustum_rejected close_kept drawn near_drawn far_drawn posed_bones triangles us sample_prepares bounds_prepares state_batches distance_rejected",t->work);
#endif
#if JGR_RIVAL_TEST
                const RivalProbeFrame *r=&rival_samples[i][k];
                fprintf(out,"RIVAL_FRAME window=%u frame=%u mode=%u count=%u overflow=%u\n",i,s->frame,r->mode,r->count,r->overflow);
                for(unsigned a=0;a<r->count;a++) {
                    fprintf(out,"RIVAL_ACTOR window=%u frame=%u",i,s->frame);
                    SPIKE_WORDS(out,"","slot member kind model handled words batches vertices triangles calls direct_draws blocked_calls blocked_draws",r->actor[a]);
                }
#endif
#if JGR_CITY_HYPOTHESES
                const CityHypothesisSample *h=city_hypothesis_samples[i]+k;
                fprintf(out,"HYP_SAMPLE window=%u frame=%u",i,s->frame);
                SPIKE_WORDS(out,"","geometry_us index_us material_us submit_us draw_us reads errors mode",*h);
#endif
            }
        }
#if JGR_CITY_SUBMISSION
        if(l->loaded && l->st.h && isolation_run.generation==spike_generation)stage_dump_frame(&l->st,out);
#endif
        fprintf(out,"END complete=1 sweep_complete=%u\n",isolation_run.completed);
        if(fflush(out) || ferror(out)){ok=0;error=errno;}if(fclose(out)){ok=0;error=errno;}
    }
    if(shot_result!=512*272*4)ok=0;
    if(sceIoSync("ms0:",0)<0)ok=0;
    runtime_log("RENDER_ISOLATION city_submission=%d saved=%d completed=%u reason=%s report=%s shot=%s shot_result=%d errno=%d\n",JGR_CITY_SUBMISSION,ok,isolation_run.completed,reason,report,shot,shot_result,error);
    runtime_log_flush();sceIoSync("ms0:",0);
    isolation_last_slot=slot;isolation_last_ok=ok;isolation_stop_requested=0;
    audio_pause_music(0);spike_capture_init(&spike_capture,1);spike_pending=(SpikeDetail){0};
    gfx_note_resume(sceKernelGetSystemTimeLow());return 2;
}
static int isolation_check(Level *l,const SpikeDetail *d,int valid)
{
    if(isolation_run.active) {
        if(!valid || isolation_run.generation!=spike_generation || isolation_stop_requested) {
            isolation_cancel(&isolation_run);gfx_raster_probe(0,0);
            return isolation_save(l,d,isolation_stop_requested ? "user_cancel":"context_changed");
        }
        if(!d->timing.probe_token || d->timing.probe_mask!=((JGR_CITY_SUBMISSION || JGR_TRAFFIC_TEST) ? isolation_run.window+1:isolation_mask(isolation_run.window))) {
            isolation_cancel(&isolation_run);gfx_raster_probe(0,0);return isolation_save(l,d,"frame_mismatch");
        }
#if JGR_RIVAL_TEST
        if(d->rivals.mode!=isolation_mask(isolation_run.window) || d->rivals.overflow) {
            isolation_cancel(&isolation_run);gfx_raster_probe(0,0);return isolation_save(l,d,"rival_scope_mismatch");
        }
#endif
#if JGR_TRAFFIC_TEST
        const TrafficDrawProbe *t=&d->traffic_probe;TrafficDrawProfile empty={0};
        unsigned off=isolation_mask(isolation_run.window)==ISO_TRAFFIC_BYPASS;
        if(t->mode!=isolation_mask(isolation_run.window) || t->calls!=1 || t->skipped!=off ||
           (off && (t->submitted_calls || memcmp(&d->traffic_draw,&empty,sizeof empty))) ||
           (!off && d->traffic_draw.frames!=1)) {
            isolation_cancel(&isolation_run);gfx_raster_probe(0,0);return isolation_save(l,d,"traffic_scope_mismatch");
        }
        float traffic_dot=0;for(unsigned k=0;k<3;k++)traffic_dot+=d->forward[k]*traffic_test_forward[k];
        if(isolation_distance(d->frame.player,traffic_test_player)>2.f ||
           isolation_distance(d->frame.eye,traffic_test_eye)>2.f || traffic_dot<.9998f) {
            isolation_cancel(&isolation_run);gfx_raster_probe(0,0);return isolation_save(l,d,"camera_moved");
        }
#endif
#if JGR_CITY_SUBMISSION
        CitySubmissionSample c;stage_city_submit_sample(&c);
        float dot=0;for(unsigned k=0;k<3;k++)dot+=d->forward[k]*city_submission_forward[k];
        const char *reason=NULL;
        if(!c.valid || c.mode!=isolation_mask(isolation_run.window) ||
           (c.mode==ISO_CITY_BYPASS && (c.batches || c.triangles)))reason="submission_mismatch";
#if JGR_CITY_HYPOTHESES
        else if(d->city.timing.enabled!=!!c.mode || d->city.timing.errors ||
                (c.mode && (d->city.timing.prepare_spans!=1 || d->city.timing.draw_spans!=1)))reason="profile_mismatch";
#endif
#if JGR_GPU_FOCUS
        else if(d->city.timing.enabled || d->city.timing.clock_reads ||
            c.texture_disabled!=(c.mode==ISO_CITY_TEXTURE ? c.texture_eligible:0))reason="gpu_focus_mismatch";
#endif
        else if(isolation_distance(d->frame.player,city_submission_player)>2.f ||
                isolation_distance(d->frame.eye,city_submission_eye)>2.f || dot<.9998f)reason="camera_moved";
        if(reason){isolation_cancel(&isolation_run);gfx_raster_probe(0,0);return isolation_save(l,d,reason);}
        if(isolation_measuring(&isolation_run)) {
            CitySubmissionWindow *w=city_submission_windows+isolation_run.window;
            if(!w->frames)w->signature=c.signature;else if(w->signature!=c.signature)w->changed++;
            w->frames++;w->entries+=c.entries;w->objects+=c.objects;w->batches+=c.batches;w->triangles+=c.triangles;
#if JGR_GPU_FOCUS
            GpuFocusWindow *g=gpu_focus_windows+isolation_run.window;
            for(unsigned j=0;j<GPU_FOCUS_COUNT;j++) {
                const GpuFocusWork *q=&d->timing.gpu_focus;
                g->calls[j]+=q->calls[j];g->bytes[j]+=q->bytes[j];g->visits[j]+=q->visits[j];
                if(!g->frames || q->calls[j]<g->min_calls[j])g->min_calls[j]=q->calls[j];
                if(q->calls[j]>g->max_calls[j])g->max_calls[j]=q->calls[j];
            }
            g->frames++;g->eligible+=c.texture_eligible;g->triangles+=c.texture_triangles;g->disabled+=c.texture_disabled;
#endif
#if JGR_CITY_HYPOTHESES
            CityHypothesisWindow *h=city_hypothesis_windows+isolation_run.window;
            const CityTiming *t=&d->city.timing;
            for(unsigned i=0;i<CITY_PHASE_COUNT;i++){h->phase[i]+=t->phase_us[i];h->calls[i]+=t->phase_calls[i];}
            for(unsigned i=0;i<CITY_HYP_WORK_COUNT;i++)h->work[i]+=c.work[i];
            h->enabled_frames+=t->enabled;h->prepare_us+=t->prepare_us;h->draw_us+=t->draw_us;h->clock_reads+=t->clock_reads;h->errors+=t->errors;
            h->calibration_steps=d->city.calibration_steps;h->calibration_us=d->city.calibration_us;
            city_hypothesis_samples[isolation_run.window][isolation_windows[isolation_run.window].count]=(CityHypothesisSample){
                t->phase_us[CITY_GEOMETRY],t->phase_us[CITY_INDICES],t->phase_us[CITY_MATERIAL],t->phase_us[CITY_SUBMISSION],
                t->draw_us,t->clock_reads,t->errors,c.mode};
#endif
        }
#endif
        if(isolation_measuring(&isolation_run))isolation_record(d,l->pl.logic_tick);
        if(isolation_advance(&isolation_run)){gfx_raster_probe(0,0);return isolation_save(l,d,"complete");}
        if(!isolation_run.frame)isolation_configure(l);
        return 0;
    }
    if(isolation_run.requested) {
        if(!valid || (JGR_CITY_SUBMISSION && !l->st.h)){isolation_cancel(&isolation_run);return 0;}
        memset(isolation_windows,0,sizeof isolation_windows);memset(isolation_samples,0,sizeof isolation_samples);
#if JGR_RIVAL_TEST
        memset(rival_samples,0,sizeof rival_samples);
#endif
#if JGR_TRAFFIC_TEST
        memset(traffic_samples,0,sizeof traffic_samples);
        memcpy(traffic_test_player,d->frame.player,12);memcpy(traffic_test_eye,d->frame.eye,12);memcpy(traffic_test_forward,d->forward,12);
#endif
        isolation_start(&isolation_run,spike_generation);isolation_stop_requested=0;
#if JGR_CITY_SUBMISSION
        memset(city_submission_windows,0,sizeof city_submission_windows);
#if JGR_GPU_FOCUS
        memset(gpu_focus_windows,0,sizeof gpu_focus_windows);
#endif
#if JGR_CITY_HYPOTHESES
        memset(city_hypothesis_windows,0,sizeof city_hypothesis_windows);memset(city_hypothesis_samples,0,sizeof city_hypothesis_samples);
#endif
        memcpy(city_submission_player,d->frame.player,12);memcpy(city_submission_eye,d->frame.eye,12);memcpy(city_submission_forward,d->forward,12);
#endif
        stage_city_profile_mode(0);chars_actor_timing_mode(0);isolation_configure(l);
    }
    return 0;
}
#endif
#endif
