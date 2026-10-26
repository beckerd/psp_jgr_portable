#include "city_hunt.h"
static CityHuntPlan city_hunt;
static CityHuntMeasure city_hunt_measure[HUNT_WINDOWS];
static unsigned city_hunt_work[HUNT_WINDOWS][3];
static float city_hunt_eye[3],city_hunt_forward[3],city_hunt_player[3];
/* Includes the stage-side 1-KiB inventory and callback mailbox allowance. */
typedef char CityHuntBudget[(sizeof isolation_run+sizeof isolation_windows+sizeof isolation_samples+
    sizeof city_hunt+sizeof city_hunt_measure+sizeof city_hunt_work+4096<=ISO_BUDGET_BYTES)?1:-1];
static float city_hunt_median(float *v,unsigned count)
{
    for(unsigned i=1;i<count;i++){float x=v[i];unsigned j=i;while(j && v[j-1]>x){v[j]=v[j-1];j--;}v[j]=x;}
    return (v[(count-1)/2]+v[count/2])*.5f;
}
static CityHuntMeasure city_hunt_window_measure(unsigned index)
{
    CityHuntMeasure m={0};float span[ISO_SAMPLES],deviation[ISO_SAMPLES];
    unsigned count=isolation_windows[index].count;if(count!=ISO_SAMPLES)return m;
    for(unsigned i=0;i<count;i++) {
        const IsolationSample *s=isolation_samples[index]+i;
        unsigned elapsed=s->gpu_finish_us-s->gpu_begin_us;
        if(!s->gpu_valid || elapsed>1000000u)return m;
        span[i]=(float)elapsed;m.work_us+=(float)(s->present_us-s->vblank_us);
    }
    m.gpu_us=city_hunt_median(span,count);m.work_us/=count;
    for(unsigned i=0;i<count;i++)deviation[i]=fabsf(span[i]-m.gpu_us);
    m.mad_us=city_hunt_median(deviation,count);m.valid=1;return m;
}
static void city_hunt_configure(void)
{
    int id=city_hunt.window[isolation_run.window];
    const CityHuntNode *n=id<0 ? NULL:city_hunt.nodes+id;
    stage_city_hunt_select(n ? n->kind:0,n ? n->material:0,n ? n->low:0,n ? n->high:0);
    gfx_raster_probe(1,0);gfx_raster_tag(isolation_run.window+1);
}
static int city_hunt_save(Level *l,const SpikeDetail *d,const char *reason)
{
    gfx_raster_probe(0,0);stage_city_hunt_select(0,0,0,0);
    audio_pause_music(1);hang_mark(HANG_DIAGNOSTIC);npcs_view_finish();traffic_me_service();
    char report[48],shot[48];SceIoStat stat;unsigned slot;
    for(slot=1;slot<1000;slot++) {
        snprintf(report,sizeof report,"jgr_cityhunt_%03u.txt",slot);snprintf(shot,sizeof shot,"jgr_cityhunt_%03u.raw",slot);
        if(sceIoGetstat(report,&stat)<0 && sceIoGetstat(shot,&stat)<0)break;
    }
    int shot_result=slot<1000 ? render_bench_dump(shot):-1;
    FILE *out=slot<1000 ? fopen(report,"wb"):NULL;int ok=out!=NULL,error=out ? 0:errno;
    if(out) {
        setvbuf(out,spike_text_buffer,_IOFBF,sizeof spike_text_buffer);
        fprintf(out,"JGR_CITY_HUNT version=1 build=%s slot=%u reason=%s completed=%u windows=%u settle=%u samples=%u splits=%u final_node=%d\n",
            crash_build_id(),slot,reason,isolation_run.completed,city_hunt.windows_used,ISO_SETTLE,ISO_SAMPLES,city_hunt.splits,city_hunt.final_node);
        fprintf(out,"METHOD suppression=scissor_1x1 cpu_preparation=unchanged geometry=retained simulation=live_30hz me_paths=unchanged selection=best_first_material_then_batch score=median_GE_list_lifetime baseline=interleaved\n");
        fprintf(out,"LIMITS gpu_span_includes_cpu_feed_stalls=1 callback_latency_included=1 depth_occlusion_changes=1 costs_not_additive=1 dynamic_scene_not_frozen=1 fine_timers=0 bounded_search=1 noise_gate_not_confidence_interval=1\n");
        fprintf(out,"HEALTH me=%d audio=%d stops=%u audio_timeouts=%u audio_fallbacks=%u quarantined=%u cpu_mhz=%d bus_mhz=%d\n",
            d->me.available,d->audio.enabled,d->me.stops,d->audio.timeouts,d->audio.fallbacks,d->audio.quarantined,scePowerGetCpuClockFrequencyInt(),scePowerGetBusClockFrequencyInt());
        fprintf(out,"SCREENSHOT path=%s result=%d width=480 height=272 stride=512 format=RGBA8888 frame=%u window_tag=%u\n",shot,shot_result,d->frame.frame,d->timing.probe_mask);
        fprintf(out,"VERIFY node=%d savings0_us=%.3f noise0_us=%.3f savings1_us=%.3f noise1_us=%.3f\n",city_hunt.final_node,city_hunt.verified_us[0],city_hunt.verified_noise_us[0],city_hunt.verified_us[1],city_hunt.verified_noise_us[1]);
        for(unsigned i=0;i<city_hunt.nodes_used;i++) {
            const CityHuntNode *n=city_hunt.nodes+i;
            fprintf(out,"NODE id=%u kind=%u material=%u low=%u high=%u count=%u cut=%u parent=%u expanded=%u tested=%u inherited=%u saved_us=%.3f noise_us=%.3f work_saved_us=%.3f\n",
                i,n->kind,n->material,n->low,n->high,n->count,n->cut,n->parent,n->expanded,n->tested,n->inherited,n->saved_us,n->noise_us,n->work_saved_us);
        }
        for(unsigned i=0;i<city_hunt.windows_used;i++) {
            const IsolationWindow *w=isolation_windows+i;if(!w->count)continue;
            const CityHuntMeasure *m=city_hunt_measure+i;
            fprintf(out,"WINDOW index=%u node=%d frames=%u first=%u last=%u stage=%u zone=%u npcs=%u vehicles=%u max_list=%u buttons=%x player=%.9g,%.9g,%.9g eye=%.9g,%.9g,%.9g forward=%.9g,%.9g,%.9g player_drift=%.6f eye_drift=%.6f angle_drift=%.6f selected_batches=%u selected_indices=%u city_visits=%u median_gpu_us=%.3f mad_gpu_us=%.3f mean_work_us=%.3f metric_valid=%u ped_wait_us=%llu render_wait_us=%llu traffic_wait_us=%llu stage_triangles=%llu stage_draws=%llu ped_drawn=%llu\n",
                i,city_hunt.window[i],w->count,w->first_frame,w->last_frame,w->stage,w->zone,w->npcs,w->vehicles,w->max_list,w->input_buttons,
                w->player_start[0],w->player_start[1],w->player_start[2],w->eye_start[0],w->eye_start[1],w->eye_start[2],w->forward_start[0],w->forward_start[1],w->forward_start[2],w->player_drift,w->eye_drift,w->angle_drift,
                city_hunt_work[i][0],city_hunt_work[i][1],city_hunt_work[i][2],m->gpu_us,m->mad_us,m->work_us,m->valid,
                (unsigned long long)w->ped_wait,(unsigned long long)w->render_wait,(unsigned long long)w->traffic_wait,(unsigned long long)w->stage_tris,(unsigned long long)w->stage_draws,(unsigned long long)w->ped_drawn);
            isolation_words(out,"CPU_US",i,w->cpu,FPS_CPU_PHASES);isolation_words(out,"PLAYER_US",i,w->player,FPS_PLAYER_PHASES);
            isolation_words(out,"PROP_US",i,w->props,FPS_PROP_PHASES);isolation_words(out,"ACTOR",i,w->actor,8);
            for(unsigned k=0;k<w->count;k++) {
                const IsolationSample *s=isolation_samples[i]+k;fprintf(out,"SAMPLE window=%u",i);
                SPIKE_WORDS(out,"","frame ticks overlap_ticks present_us logic_us submit_us overlap_logic_us ge_wait_us vblank_us gpu_begin_us gpu_tail_us gpu_finish_us gpu_valid fence_begin_us player_us traffic_us contacts_us",*s);
            }
        }
        if(l->loaded && l->st.h && isolation_run.generation==spike_generation) {
            stage_city_hunt_dump(&l->st,out);stage_dump_frame(&l->st,out);
        }
        fprintf(out,"END complete=1 search_complete=%u\n",isolation_run.completed);
        if(fflush(out) || ferror(out)){ok=0;error=errno;}if(fclose(out)){ok=0;error=errno;}
    }
    if(shot_result!=512*272*4)ok=0;
    if(sceIoSync("ms0:",0)<0)ok=0;
    runtime_log("CITY_HUNT saved=%d completed=%u reason=%s report=%s shot=%s errno=%d\n",ok,isolation_run.completed,reason,report,shot,error);
    runtime_log_flush();sceIoSync("ms0:",0);stage_city_hunt_end();
    isolation_last_slot=slot;isolation_last_ok=ok;isolation_stop_requested=0;
    audio_pause_music(0);spike_capture_init(&spike_capture,1);spike_pending=(SpikeDetail){0};gfx_note_resume(sceKernelGetSystemTimeLow());return 2;
}
static int isolation_check(Level *l,const SpikeDetail *d,int valid)
{
    if(isolation_run.active) {
        const char *reason=NULL;unsigned work[4];stage_city_hunt_frame(work);
        if(!valid || isolation_run.generation!=spike_generation)reason="context_changed";
        else if(isolation_stop_requested)reason="user_cancel";
        else if(!d->timing.probe_token || d->timing.probe_mask!=isolation_run.window+1)reason="frame_mismatch";
        else if(work[3])reason="inventory_unavailable";
        else {
            float dot=0;for(unsigned k=0;k<3;k++)dot+=d->forward[k]*city_hunt_forward[k];
            if(isolation_distance(d->frame.player,city_hunt_player)>2.f || isolation_distance(d->frame.eye,city_hunt_eye)>2.f || dot<.9998f)reason="camera_moved";
        }
        if(reason){isolation_cancel(&isolation_run);return city_hunt_save(l,d,reason);}
        if(isolation_measuring(&isolation_run)) {
            isolation_record(d,l->pl.logic_tick);
            for(unsigned k=0;k<3;k++)city_hunt_work[isolation_run.window][k]+=work[k];
        }
        if(++isolation_run.frame<ISO_SETTLE+ISO_SAMPLES)return 0;
        city_hunt_measure[isolation_run.window]=city_hunt_window_measure(isolation_run.window);
        isolation_run.frame=0;isolation_run.window++;
        if(isolation_run.window==city_hunt.windows_used) {
            city_hunt_group_complete(&city_hunt,city_hunt_measure,stage_city_hunt_partition);
            if(city_hunt.done) {
                isolation_run.active=0;isolation_run.completed=!city_hunt.failed;
                if(city_hunt.failed)isolation_run.cancelled=1;
                return city_hunt_save(l,d,city_hunt.failed ? "invalid_metric_or_capacity":"complete");
            }
        }
        city_hunt_configure();return 0;
    }
    if(isolation_run.requested) {
        if(!valid || !l->st.h){isolation_cancel(&isolation_run);return 0;}
        memset(isolation_windows,0,sizeof isolation_windows);memset(isolation_samples,0,sizeof isolation_samples);
        memset(city_hunt_measure,0,sizeof city_hunt_measure);memset(city_hunt_work,0,sizeof city_hunt_work);
        memcpy(city_hunt_eye,d->frame.eye,12);memcpy(city_hunt_forward,d->forward,12);memcpy(city_hunt_player,d->frame.player,12);
        isolation_start(&isolation_run,spike_generation);isolation_stop_requested=0;city_hunt_start(&city_hunt);
        stage_city_hunt_begin(&l->st);stage_city_profile_mode(0);chars_actor_timing_mode(0);city_hunt_configure();
    }
    return 0;
}
