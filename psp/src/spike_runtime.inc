/* One-shot physical-frame evidence. No file I/O until armed frame trips.
   Included after Level; all persistent storage is static, never PSP stack. */
#include "spike_capture.h"
#include "view_capture.h"
#include "me.h"
#include "rival_probe.h"
typedef char SpikeHomeButtonMatchesSdk[(SPIKE_CAPTURE_HOME_BUTTON==PSP_CTRL_HOME) ? 1:-1];
typedef struct {
    SpikeFrame frame;GfxFrameSample timing;
    StageProfile stage;StageCityProfile city;ColProfile collision;PlayerProfile player;
    PathWorldProfile traffic;TrafficDrawProfile traffic_draw;
    CharWorkStats actors[CHAR_WORK_COUNT];NpcOcclusionProfile peds;
    float view[16],proj[16],clip[16],forward[3],yaw,pitch;
    unsigned tick,buttons,overlap_buttons,latest_buttons,log_bytes,log_calls,profile_us,ram_profile_us,snapshot_us;
    int context_running,context_suspended;
    int state,set,scene,phase,cull,wire,vsync,npcs,vehicles;
    char mission[16];
#if JGR_VIEW_CAPTURE
    FpsProfileTotal fps;unsigned actor_me[8],actor_me_vertices[6];
    CharPedSharedProfile native_peds;CharPedPacketProfile packets;CharArrowProfile arrows;
    SkyMeProfile sky;AudioMeProfile audio;MeProfile me;
#if JGR_RIVAL_TEST
    RivalProbeFrame rivals;
#endif
#if JGR_TRAFFIC_TEST
    TrafficDrawProbe traffic_probe;
#endif
#endif
} SpikeDetail;
static SpikeCapture spike_capture;
static ViewCapture view_capture;
#if JGR_VIEW_CAPTURE
typedef struct {
    int id,type,model,list,animation,visible,near,occluded;
    float pos[3],yaw,frame,opacity;
} ViewCapturePed;
typedef struct {PathObject task;unsigned model[2];int near_model,close_draw;} ViewCaptureVehicle;
static struct {
    unsigned frame,ped_count,vehicle_count;
    ViewCapturePed peds[MAX_PED];ViewCaptureVehicle vehicles[PATHWORLD_CAPACITY];
} view_scene;
#endif
static SpikeDetail spike_pending,spike_before;
static unsigned spike_generation,spike_seen_serial,spike_log_start,spike_bytes_start,spike_calls_start,spike_profile_start,spike_ram_start;
static unsigned spike_present_log,spike_present_bytes,spike_present_calls;
static unsigned spike_fixture;
static ColProfile spike_overlap_collision;
static PlayerProfile spike_overlap_player;
static PathWorldProfile spike_overlap_traffic;
static char spike_text_buffer[4096];
static const char spike_city_names[]="setup source_selection frustum occlusion traversal material geometry index_assembly submission instance_prepare";
static void spike_begin_counters(void)
{
    if(!JGR_DIAGNOSTICS || !spike_enabled)return;
    stage_profile_totals(&spike_before.stage);col_profile_totals(&spike_before.collision);
    player_profile_totals(&spike_before.player);pathworld_profile_totals(&spike_before.traffic);
    traffic_draw_totals(&spike_before.traffic_draw);chars_work_totals(spike_before.actors);
    npcs_occlusion_totals(&spike_before.peds);
#if JGR_VIEW_CAPTURE
    chars_actor_me_totals(spike_before.actor_me);
    chars_actor_me_vertex_totals(spike_before.actor_me_vertices);
    chars_ped_shared_totals(&spike_before.native_peds);chars_ped_packet_totals(&spike_before.packets);
    chars_arrow_totals(&spike_before.arrows);sky_me_profile(&spike_before.sky);
#endif
}
/* All these profile structs consist exclusively of unsigned counters.
   memcpy avoids aliasing assumptions. Collision byte gauges are restored. */
static void spike_delta(void *out,const void *before,unsigned bytes)
{
    unsigned char *p=out;const unsigned char *b=before;
    for(unsigned i=0;i<bytes;i+=sizeof(unsigned)){unsigned x,y;memcpy(&x,p+i,sizeof x);memcpy(&y,b+i,sizeof y);x-=y;memcpy(p+i,&x,sizeof x);}
}
static void spike_save_submit(Level *l,unsigned frame,int eligible,int state,
    const float *eye,const float *forward,const float *view,const float *proj,const float *clip,
    float yaw,float pitch,unsigned buttons,int cull,int wire,int vsync)
{
    if(!JGR_DIAGNOSTICS || !spike_enabled)return;
    unsigned snapshot_started=sceKernelGetSystemTimeLow();
    SpikeDetail *d=&spike_pending;memset(d,0,sizeof *d);
    if(!gfx_capture_submitted(&d->timing))return;
    eligible=eligible && spike_capture_context_valid(running,power_sleeping || power_resumed,buttons,buttons,buttons);
    d->frame=(SpikeFrame){.frame=frame,.generation=spike_generation,.eligible=eligible,
        .stage=l->id,.mission=l->mrec ? (int)(l->mrec-missions):-1,.zone=l->cur_zone};
    d->frame.player[0]=l->pl.x;d->frame.player[1]=l->pl.y;d->frame.player[2]=l->pl.z;
    memcpy(d->frame.eye,eye,12);memcpy(d->forward,forward,12);memcpy(d->view,view,64);memcpy(d->proj,proj,64);memcpy(d->clip,clip,64);
    d->yaw=yaw;d->pitch=pitch;d->tick=l->pl.logic_tick;d->buttons=buttons;
    d->state=state;d->set=l->set_idx;d->scene=l->scene.vm.id;d->phase=l->ms.phase;
    d->cull=cull;d->wire=wire;d->vsync=vsync;d->npcs=npcs_active(&l->npcs);d->vehicles=l->traffic ? l->traffic->world.count:0;
    snprintf(d->mission,sizeof d->mission,"%.15s",l->mrec ? l->mrec->name:"?");
#define SNAP(member,fn) fn(&d->member);spike_delta(&d->member,&spike_before.member,sizeof d->member)
    SNAP(stage,stage_profile_totals);SNAP(player,player_profile_totals);SNAP(traffic,pathworld_profile_totals);SNAP(traffic_draw,traffic_draw_totals);
    col_profile_totals(&d->collision);unsigned a=d->collision.grid_bytes,b=d->collision.grid_indexed_bytes,c=d->collision.grid_dirty_bytes;
    spike_delta(&d->collision,&spike_before.collision,sizeof d->collision);
    d->collision.grid_bytes=a;d->collision.grid_indexed_bytes=b;d->collision.grid_dirty_bytes=c;
    chars_work_totals(d->actors);spike_delta(d->actors,spike_before.actors,sizeof d->actors);
    SNAP(peds,npcs_occlusion_totals);
#if JGR_VIEW_CAPTURE
    chars_actor_me_totals(d->actor_me);spike_delta(d->actor_me,spike_before.actor_me,sizeof d->actor_me);
    chars_actor_me_vertex_totals(d->actor_me_vertices);spike_delta(d->actor_me_vertices,spike_before.actor_me_vertices,sizeof d->actor_me_vertices);
    SNAP(native_peds,chars_ped_shared_totals);SNAP(packets,chars_ped_packet_totals);
    SNAP(arrows,chars_arrow_totals);SNAP(sky,sky_me_profile);
    audio_me_profile_read(&d->audio);me_profile_snapshot(&d->me);
    fps_profile_pending(&d->fps);
#if JGR_RIVAL_TEST
    rival_probe_snapshot(&d->rivals);
#endif
#if JGR_TRAFFIC_TEST
    traffic_draw_probe_snapshot(&d->traffic_probe);
#endif
    d->frame.detail_level=view_capture_level(&view_capture);
    d->frame.player_ticks=d->fps.player_ticks;
    d->frame.ped_wait_us=(unsigned)d->fps.ped_wait_us;
    d->frame.render_wait_us=(unsigned)d->fps.render_wait_us;
    d->frame.traffic_wait_us=(unsigned)d->fps.traffic_wait_us;
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)d->frame.cpu_us[i]=(unsigned)d->fps.cpu_us[i];
    for(unsigned i=0;i<FPS_PLAYER_PHASES;i++)d->frame.player_us[i]=(unsigned)d->fps.player_us[i];
    for(unsigned i=0;i<FPS_PROP_PHASES;i++)d->frame.prop_us[i]=(unsigned)d->fps.prop_us[i];
    memcpy(d->frame.forward,forward,sizeof d->frame.forward);
#endif
#undef SNAP
    d->frame.stage_draws=d->stage.draw_calls;d->frame.stage_tris=l->st.drawn_tris;
    d->frame.logic_us=d->timing.logic_us;d->frame.submit_us=d->timing.submit_us;d->frame.list_bytes=d->timing.list_bytes;
    d->frame.log_us=spike_log_us-spike_log_start;d->log_bytes=spike_log_bytes-spike_bytes_start;d->log_calls=spike_log_calls-spike_calls_start;
    d->profile_us=spike_profile_us-spike_profile_start;d->ram_profile_us=runtime_profile_collect_us-spike_ram_start;
    stage_city_profile_get(&d->city);
    memcpy(d->frame.city_us,d->city.timing.phase_us,sizeof d->frame.city_us);
    d->frame.city_clock_reads=d->city.timing.clock_reads;
    stage_capture_submit(&l->st);
#if JGR_VIEW_CAPTURE
    if(view_capture.remaining==1) {
        view_scene.frame=frame;view_scene.ped_count=view_scene.vehicle_count=0;
        for(int i=0;i<l->npcs.count && i<MAX_PED;i++) {
            const Ped *p=l->npcs.p+i;if(!p->active)continue;
            view_scene.peds[view_scene.ped_count++]=(ViewCapturePed){.id=i,.type=p->type,.model=p->pmodel,.list=p->list,.animation=p->anim,
                .visible=p->visible,.near=p->near,.occluded=(l->npcs.occluded[i/8]>>(i%8))&1,
                .pos={p->x,p->y,p->z},.yaw=p->yaw,.frame=p->frame,.opacity=p->opacity};
        }
        if(l->traffic)for(unsigned i=0;i<PATHWORLD_CAPACITY;i++) {
            const PathInstance *v=l->traffic->world.slots+i;if(!v->active)continue;
            view_scene.vehicles[view_scene.vehicle_count++]=(ViewCaptureVehicle){.task=v->task,
                .model={v->model[0],v->model[1]},.near_model=v->near_model,.close_draw=v->close_draw};
        }
    }
#endif
    d->snapshot_us=sceKernelGetSystemTimeLow()-snapshot_started;
}
static void spike_words(FILE *out,const char *tag,const char *names,const void *data,unsigned bytes)
{
    const unsigned char *p=data;fprintf(out,"%s",tag);
    for(unsigned i=0;i<bytes;i+=sizeof(unsigned)){
        const char *end=strchr(names,' ');unsigned n=end ? (unsigned)(end-names):(unsigned)strlen(names),value;
        memcpy(&value,p+i,sizeof value);fprintf(out," %.*s=%u",(int)n,names,value);names=end ? end+1:"?";
    }fputc('\n',out);
}
#define SPIKE_WORDS(out,tag,names,obj) spike_words(out,tag,names,&(obj),sizeof(obj))
static void spike_write_detail(FILE *out,const SpikeDetail *d)
{
    fprintf(out,"CONTEXT frame=%u overlapping_frame=%u mission=%s record=%d stage=%d zone=%d set=%d scene=%d phase=%d tick=%u buttons=%x cull=%d wire=%d vsync=%d npcs=%d vehicles=%d\n",d->frame.frame,d->frame.overlap_frame,d->mission,d->frame.mission,d->frame.stage,d->frame.zone,d->set,d->scene,d->phase,d->tick,d->buttons,d->cull,d->wire,d->vsync,d->npcs,d->vehicles);
    fprintf(out,"INPUT submitted_buttons=%x overlap_buttons=%x latest_buttons=%x running=%d suspended=%d home_excluded=1\n",d->buttons,d->overlap_buttons,d->latest_buttons,d->context_running,d->context_suspended);
    fprintf(out,"CAMERA eye=%.9g,%.9g,%.9g forward=%.9g,%.9g,%.9g yaw=%.9g pitch=%.9g player=%.9g,%.9g,%.9g\n",d->frame.eye[0],d->frame.eye[1],d->frame.eye[2],d->forward[0],d->forward[1],d->forward[2],atan2f(d->forward[0],d->forward[2]),asinf(fmaxf(-1.f,fminf(1.f,d->forward[1]))),d->frame.player[0],d->frame.player[1],d->frame.player[2]);
    const float *matrices[]={d->view,d->proj,d->clip};const char *names[]={"VIEW","PROJECTION","CLIP"};
    for(int i=0;i<3;i++){fprintf(out,"%s",names[i]);for(int j=0;j<16;j++)fprintf(out," %.9g",matrices[i][j]);fputc('\n',out);}
    fprintf(out,"TIMING present_us=%u span_us=%u displayed_logic_us=%u displayed_submit_us=%u ge_wait_us=%u vblank_us=%u overlap_logic_us=%u list_bytes=%u list_capacity=%u\n",d->timing.present_us,d->timing.span_us,d->timing.logic_us,d->timing.submit_us,d->timing.ge_us,d->timing.vblank_us,d->timing.overlap_logic_us,d->timing.list_bytes,d->timing.list_capacity);
    fprintf(out,"DIAGNOSTIC submit_snapshot_us=%u actor_timing_enabled=%d\n",d->snapshot_us,chars_actor_timing_enabled());
    SPIKE_WORDS(out,"DRAW_US","other sky city props actors effects hud tags",d->timing.section_us);
    SPIKE_WORDS(out,"LOGIC_US","other player rivals npcs mission cans gangs",d->timing.logic_section_us);
    SPIKE_WORDS(out,"OVERLAP_LOGIC_US","other player rivals npcs mission cans gangs",d->timing.overlap_section_us);
    fprintf(out,"LOGGER displayed_work_us=%u displayed_bytes=%u displayed_calls=%u profile_format_and_write_us=%u interval_io_us=%u interval_bytes=%u interval_calls=%u overlap_profile_us=%u overlap_log_us=%u write_errors=%u\n",d->frame.log_us,d->log_bytes,d->log_calls,d->profile_us,spike_log_us-spike_present_log,spike_log_bytes-spike_present_bytes,spike_log_calls-spike_present_calls,spike_profile_us-spike_profile_start,spike_log_us-spike_log_start,spike_log_errors);
    fprintf(out,"RAM_PROFILER displayed_collect_us=%u overlap_collect_us=%u\n",d->ram_profile_us,runtime_profile_collect_us-spike_ram_start);
    static const char stage_names[]="fast_triangles tested_triangles rejected_triangles clipped_triangles clipped_vertices draw_calls tested_batches rejected_batches tested_groups accepted_groups rejected_groups classified_vertices scalar_vertices reduced_group_masks cached_calls sorted_batches material_calls joined_draws joined_index_bytes index_cache_hits visibility_us box_rejected occlusion_tests occlusion_rejected occluders visibility_frames occlusion_searches selection_us selection_frames sector_rejected range_rejected near_selected far_selected prop_candidates prop_sector_rejected prop_range_rejected prop_selected prop_prepared prop_prepare_hits prop_empty_passes prop_instance_draws mesh_bound_tests mesh_coarse_decisions occlusion_batch_tests occlusion_batches occlusion_batch_triangles clip_reject_tests clip_reject_hits city_list_objects city_object_visits city_empty_passes";
    SPIKE_WORDS(out,"STAGE",stage_names,d->stage);
    const CityTiming *city=&d->city.timing;
    unsigned phase_sum=0;for(unsigned i=0;i<CITY_PHASE_COUNT;i++)phase_sum+=city->phase_us[i];
    fprintf(out,"CITY_TIMING enabled=%u prepare_spans=%u draw_spans=%u prepare_us=%u draw_us=%u phase_sum_us=%u clock_reads=%u errors=%u calibration_steps=%u calibration_us=%u\n",
        city->enabled,city->prepare_spans,city->draw_spans,city->prepare_us,city->draw_us,phase_sum,city->clock_reads,city->errors,d->city.calibration_steps,d->city.calibration_us);
    SPIKE_WORDS(out,"CITY_PHASE_US",spike_city_names,city->phase_us);
    SPIKE_WORDS(out,"CITY_PHASE_ENTRIES",spike_city_names,city->phase_calls);
    SPIKE_WORDS(out,"CITY_WORK",stage_names,d->city.work);
    fprintf(out,"CITY_DRAWN objects=%u batches=%u triangles=%u texture_switches=%u\n",d->city.drawn_objects,d->city.drawn_batches,d->city.drawn_triangles,d->city.texture_switches);
    fprintf(out,"CITY_NOTE exclusive=1 elapsed_wall_time=1 includes_preemption=1 gpu_execution_time=0 later_props_excluded=1 overhead_subtracted=0 calibration_is_estimate=1 cached_packet_setup_and_call_charged_to_submission=1 geometry_includes_classification_clipping_and_output_copy=1 traversal_includes_pass_bookkeeping=1\n");
    SPIKE_WORDS(out,"COLLISION","ray_queries body_queries ray_us body_us plane_hits plane_misses body_plane_hits body_plane_misses ray_reject_reuse body_reject_reuse source_entries source_patches source_triangles patch_batches ray_query_reuse body_query_reuse ray_reuse_overflow body_reuse_overflow candidate_hits candidate_misses candidate_overflows grid_publishes grid_rebuilds grid_reused_rects grid_changed_rects grid_fallbacks grid_bytes grid_bounds_us grid_copy_us grid_update_us grid_indexed_publishes grid_indexed_bytes grid_unchanged_triangles grid_unchanged_vertices grid_unchanged_cells grid_cell_code_same grid_cell_rect_skips grid_rect_evaluated grid_dirty_publishes grid_dirty_visited grid_dirty_skipped grid_dirty_builds grid_dirty_fallbacks grid_dirty_bytes candidate_overflow_hits",d->collision);
    SPIKE_WORDS(out,"PLAYER","ticks total_us animation_us body_us ground_us audio_us camera_us effects_us body_prepared_bones body_reused_bones",d->player);
    SPIKE_WORDS(out,"TRAFFIC_LOGIC","ticks objects root_us body_us surface_us grip_us total_us body_prepared",d->traffic);
    SPIKE_WORDS(out,"TRAFFIC_DRAW","frames candidates source_rejected frustum_rejected close_kept drawn near_drawn far_drawn posed_bones triangles us sample_prepares bounds_prepares state_batches distance_rejected",d->traffic_draw);
#if JGR_VIEW_CAPTURE
    SPIKE_WORDS(out,"ACTOR_ME","queued drawn culled late unavailable prepare_us submit_us drain_us",d->actor_me);
    SPIKE_WORDS(out,"ACTOR_ME_VERTICES","actors vertices gpu_weight_slots_avoided draws command_words vertex_bytes",d->actor_me_vertices);
    SPIKE_WORDS(out,"PED_NATIVE","actors fallback_actors source_vertices unique_positions draws triangles indices vertex_bytes built reused transform_us gather_us submit_us",d->native_peds);
    SPIKE_WORDS(out,"PED_PACKETS","draws strip_draws source_vertices vertices source_indices indices triangles built reused fallbacks",d->packets);
    SPIKE_WORDS(out,"ARROWS","scopes requests drawn culled reference pose_built pose_reused draw_calls total_us",d->arrows);
    SPIKE_WORDS(out,"SKY_ME_FRAME","submitted drawn late busy unavailable cancelled overflow cpu_draws",d->sky);
    fprintf(out,"ME_SUBMITTED available=%d jobs=%u timeouts=%u wait_us=%u max_wait_us=%u submit_us=%u polls=%u\n",d->me.available,d->me.jobs,d->me.timeouts,d->me.wait_us,d->me.max_wait_us,d->me.submit_us,d->me.polls);
    fprintf(out,"AUDIO_SUBMITTED enabled=%d jobs=%u timeouts=%u fallbacks=%u quarantined=%u\n",d->audio.enabled,d->audio.jobs,d->audio.timeouts,d->audio.fallbacks,d->audio.quarantined);
    fprintf(out,"ME_STOP stops=%u first_caller=%08x first_us=%u first_function=%08x\n",d->me.stops,d->me.stop_caller,d->me.stop_us,d->me.stop_function);
    fprintf(out,"AUDIO_HEALTH full_callback=%d verify=%d mix_verify=%d mix_fail_kind=%u mix_fail_result=%d mix_fail_wait_us=%u mix_fail_timeout_us=%u recoveries=%u suspends=%u resumes=%u resume_errors=%u\n",d->audio.full_callback,d->audio.verify_status,d->audio.mix_verify_status,d->audio.mix_fail_kind,d->audio.mix_fail_result,d->audio.mix_fail_wait_us,d->audio.mix_fail_timeout_us,d->audio.mix_recoveries,d->audio.suspends,d->audio.resumes,d->audio.resume_errors);
    fprintf(out,"ME_FRAME ped_wait_us=%llu render_wait_us=%llu traffic_wait_us=%llu ped_jobs=%u ped_fallbacks=%u traffic_jobs=%u traffic_late=%u traffic_fallbacks=%u traffic_prefetched=%u traffic_invalidated=%u\n",
        d->fps.ped_wait_us,d->fps.render_wait_us,d->fps.traffic_wait_us,d->fps.ped_jobs,d->fps.ped_fallbacks,d->fps.traffic_jobs,d->fps.traffic_late,d->fps.traffic_fallbacks,d->fps.traffic_prefetched,d->fps.traffic_invalidated);
#endif
    for(int i=0;i<CHAR_WORK_COUNT;i++){fprintf(out,"ACTOR_CLASS id=%d timing_enabled=%d\n",i,chars_actor_timing_enabled());SPIKE_WORDS(out,"ACTOR_WORK","calls total_us pose_us bounds_us packet_us skin_us bones bone_uploads skin_draws skin_vertices cpu_skin_us culled",d->actors[i]);}
}
#include "isolation_runtime.inc"
#include "gpu_replay_runtime.inc"
static int spike_check(Level *l,unsigned frame,int eligible,unsigned overlap_buttons)
{
    if(!JGR_DIAGNOSTICS || !spike_enabled)return 0;
    GfxFrameSample sample;if(!gfx_capture_latest(&sample) || sample.serial==spike_seen_serial)return 0;
    spike_seen_serial=sample.serial;
    SpikeDetail *d=&spike_pending;
    /* HOME may become visible while next-frame logic or the natural GE
       fence runs. Recheck after the fence, as well as both frame inputs.
       A system dialog/exit must break arming, not become a gameplay hitch. */
    SceCtrlData latest={0};int input_ready=sceCtrlPeekBufferPositive(&latest,1)>0;
    d->overlap_buttons=overlap_buttons;d->latest_buttons=latest.Buttons;
    d->context_running=running;d->context_suspended=power_sleeping || power_resumed;
    int valid=eligible && input_ready && d->frame.eligible && sample.present_us!=0 &&
        spike_capture_context_valid(d->context_running,d->context_suspended,d->buttons,overlap_buttons,latest.Buttons) &&
        d->frame.generation==spike_generation && d->timing.serial==sample.serial;
    d->frame.eligible=valid;d->frame.overlap_frame=frame;d->frame.present_us=sample.present_us;
    d->frame.ge_us=sample.ge_us;d->frame.vblank_us=sample.vblank_us;d->timing=sample;
#if JGR_GPU_REPLAY
    {int result=replay_control(l,d,valid);
     spike_present_log=spike_log_us;spike_present_bytes=spike_log_bytes;spike_present_calls=spike_log_calls;
     return result;}
#endif
#if JGR_RENDER_ISOLATION
    if(isolation_run.active || isolation_run.requested) {
        int result=isolation_check(l,d,valid);
        spike_present_log=spike_log_us;spike_present_bytes=spike_log_bytes;spike_present_calls=spike_log_calls;
        return result;
    }
#endif
    int fire;
    if(JGR_VIEW_CAPTURE) {
        spike_capture_record(&spike_capture,&d->frame);
        int action=view_capture_complete(&view_capture,valid,d->frame.frame,spike_generation,spike_capture.count);
        if(action==VIEW_CAPTURE_BEGIN){stage_city_profile_mode(1);chars_actor_timing_mode(1);}
        if(action==VIEW_CAPTURE_CANCEL){stage_city_profile_mode(0);chars_actor_timing_mode(0);}
        fire=action==VIEW_CAPTURE_SAVE;
    } else fire=spike_capture_observe(&spike_capture,&d->frame);
    if(!fire){spike_present_log=spike_log_us;spike_present_bytes=spike_log_bytes;spike_present_calls=spike_log_calls;return 0;}
    col_profile_totals(&spike_overlap_collision);
    spike_delta(&spike_overlap_collision,&spike_before.collision,sizeof spike_overlap_collision);
    player_profile_totals(&spike_overlap_player);spike_delta(&spike_overlap_player,&spike_before.player,sizeof spike_overlap_player);
    pathworld_profile_totals(&spike_overlap_traffic);spike_delta(&spike_overlap_traffic,&spike_before.traffic,sizeof spike_overlap_traffic);
    /* Trigger is latched and all measured fields fixed before any capture I/O. */
    audio_pause_music(1);hang_mark(HANG_DIAGNOSTIC);
    /* Next-frame NPC movement/visibility can still own the live Ped array.
       Fence it AFTER timing ends, before the explicitly labelled live dump. */
    unsigned fence_started=sceKernelGetSystemTimeLow();npcs_view_finish();traffic_me_service();
    unsigned diagnostic_fence_us=sceKernelGetSystemTimeLow()-fence_started;
    char report[48],shot[48];SceIoStat stat;unsigned slot;
    for(slot=1;slot<1000;slot++){snprintf(report,sizeof report,JGR_VIEW_CAPTURE ? "jgr_view_%03u.txt":"jgr_spike_%03u.txt",slot);snprintf(shot,sizeof shot,JGR_VIEW_CAPTURE ? "jgr_view_%03u.raw":"jgr_spike_%03u.raw",slot);if(sceIoGetstat(report,&stat)<0 && sceIoGetstat(shot,&stat)<0)break;}
    int shot_result=slot<1000 ? render_bench_dump(shot):-1;
    FILE *out=slot<1000 ? fopen(report,"wb"):NULL;int ok=out!=NULL,report_errno=out ? 0:errno;
    if(out){setvbuf(out,spike_text_buffer,_IOFBF,sizeof spike_text_buffer);
        fprintf(out,"%s version=2 build=%s threshold_us=%u warmup=%u history=%u synthetic=%u\n",JGR_VIEW_CAPTURE ? "JGR_VIEW_CAPTURE":"JGR_SPIKE",crash_build_id(),SPIKE_CAPTURE_THRESHOLD_US,SPIKE_CAPTURE_WARMUP,spike_capture.count,spike_fixture);
        fprintf(out,"CAPTURE mode=%s slot=%u request_frame=%u baseline_frames=%u detail_warmup=%u detail_samples=%u diagnostic_fence_us=%u file_io_after_measurement=1 ab_switching=0\n",JGR_VIEW_CAPTURE ? "manual":"automatic",slot,view_capture.request_frame,VIEW_CAPTURE_BASELINE,VIEW_CAPTURE_WARMUP,VIEW_CAPTURE_SAMPLES,diagnostic_fence_us);
        fprintf(out,"NOTES raw_swap_interval_includes_logger_and_audio_preemption=1 ge_wait_is_not_gpu_busy=1 per_actor_times_unavailable_unless_enabled=1 current_logic_already_advanced=1 city_masks_are_submission_eligibility=1\n");
        fprintf(out,"SCREENSHOT path=%s result=%d width=480 height=272 stride=512 format=RGBA8888\n",shot,shot_result);
        fprintf(out,"SCREENSHOT_IO stage=%s display_result=%d source_stride=%d source_format=%d open_result=%d write_result=%d close_result=%d\n",render_capture_status.stage ? render_capture_status.stage:"not_attempted",render_capture_status.display,render_capture_status.stride,render_capture_status.format,render_capture_status.open,render_capture_status.write,render_capture_status.close);
        struct mallinfo mi=mallinfo();fprintf(out,"MEMORY heap_free=%u arena=%u used=%u kernel_free=%u kernel_largest=%u cpu_mhz=%d bus_mhz=%d\n",(unsigned)mi.fordblks,(unsigned)mi.arena,(unsigned)mi.uordblks,sceKernelTotalFreeMemSize(),sceKernelMaxFreeMemSize(),scePowerGetCpuClockFrequencyInt(),scePowerGetBusClockFrequencyInt());
        spike_write_detail(out,d);
        fprintf(out,"OVERLAP_COLLISION ray_queries=%u body_queries=%u ray_us=%u body_us=%u source_triangles=%u patch_batches=%u source_entries=%u candidate_hits=%u candidate_misses=%u candidate_overflows=%u candidate_overflow_hits=%u\n",spike_overlap_collision.ray_queries,spike_overlap_collision.body_queries,spike_overlap_collision.ray_us,spike_overlap_collision.body_us,spike_overlap_collision.source_triangles,spike_overlap_collision.patch_batches,spike_overlap_collision.source_entries,spike_overlap_collision.candidate_hits,spike_overlap_collision.candidate_misses,spike_overlap_collision.candidate_overflows,spike_overlap_collision.candidate_overflow_hits);
        SPIKE_WORDS(out,"OVERLAP_PLAYER","ticks total_us animation_us body_us ground_us audio_us camera_us effects_us body_prepared_bones body_reused_bones",spike_overlap_player);
        SPIKE_WORDS(out,"OVERLAP_TRAFFIC","ticks objects root_us body_us surface_us grip_us total_us body_prepared",spike_overlap_traffic);
        SPIKE_WORDS(out,"PEDESTRIAN_OCCLUSION","frames enabled_frames candidates tested hidden kept prepare_skipped draw_skipped query_us occluders late_tested late_hidden aggressive_frames rays ray_blocked ray_uncertain ray_unavailable ray_triangles ray_steps proxy_frames proxy_tests proxy_blocked",d->peds);
        for(unsigned i=0;i<spike_capture.count;i++){const SpikeFrame *f=spike_capture_history(&spike_capture,i);
            fprintf(out,"HISTORY frame=%u overlap_frame=%u present_us=%u logic_us=%u submit_us=%u ge_us=%u vblank_us=%u log_us=%u list=%u stage_draws=%u stage_tris=%u stage=%d mission=%d zone=%d player=%.9g,%.9g,%.9g eye=%.9g,%.9g,%.9g\n",f->frame,f->overlap_frame,f->present_us,f->logic_us,f->submit_us,f->ge_us,f->vblank_us,f->log_us,f->list_bytes,f->stage_draws,f->stage_tris,f->stage,f->mission,f->zone,f->player[0],f->player[1],f->player[2],f->eye[0],f->eye[1],f->eye[2]);
            fprintf(out,"HISTORY_CITY frame=%u clock_reads=%u",f->frame,f->city_clock_reads);
            SPIKE_WORDS(out,"",spike_city_names,f->city_us);
#if JGR_VIEW_CAPTURE
            fprintf(out,"HISTORY_VIEW frame=%u level=%u ticks=%u ped_wait_us=%u render_wait_us=%u traffic_wait_us=%u forward=%.9g,%.9g,%.9g\n",f->frame,f->detail_level,f->player_ticks,f->ped_wait_us,f->render_wait_us,f->traffic_wait_us,f->forward[0],f->forward[1],f->forward[2]);
            fprintf(out,"HISTORY_CPU frame=%u",f->frame);SPIKE_WORDS(out,"","logic_other player rivals npcs mission cans gangs draw_other sky city props actors effects hud tags city_prepare ped_proxies ped_occlusion pose_prepare ped_queue npc_draw ped_submit",f->cpu_us);
            fprintf(out,"HISTORY_PLAYER frame=%u",f->frame);SPIKE_WORDS(out,"","remainder npc_wait world traffic prop_contacts vehicle_contacts camera audio",f->player_us);
            fprintf(out,"HISTORY_PROPS frame=%u",f->frame);SPIKE_WORDS(out,"","remainder placed traffic doors_barriers other_scenery combat",f->prop_us);
#endif
        }
        stage_dump_frame(&l->st,out);
#if JGR_VIEW_CAPTURE
        fprintf(out,"SUBMITTED_ACTORS frame=%u peds=%u vehicles=%u\n",view_scene.frame,view_scene.ped_count,view_scene.vehicle_count);
        for(unsigned i=0;i<view_scene.ped_count;i++) {
            const ViewCapturePed *p=view_scene.peds+i;
            fprintf(out,"SUBMITTED_PED id=%d type=%d model=%d list=%d animation=%d visible=%d near=%d occluded=%d xyz=%.9g,%.9g,%.9g yaw=%.9g animation_frame=%.9g opacity=%.9g\n",p->id,p->type,p->model,p->list,p->animation,p->visible,p->near,p->occluded,p->pos[0],p->pos[1],p->pos[2],p->yaw,p->frame,p->opacity);
        }
        for(unsigned i=0;i<view_scene.vehicle_count;i++) {
            const ViewCaptureVehicle *v=view_scene.vehicles+i;const PathObject *p=&v->task;
            fprintf(out,"SUBMITTED_VEHICLE handle=%u type=%u track=%u state=%d mode=%d model=%u,%u near=%d close=%d frame=%.9g xyz=%.9g,%.9g,%.9g rotation=%d,%d,%d\n",(unsigned)p->handle,(unsigned)p->type,(unsigned)p->track,p->state,p->mode,v->model[0],v->model[1],v->near_model,v->close_draw,p->frame,p->pos[0],p->pos[1],p->pos[2],(int)p->rotation[0],(int)p->rotation[1],(int)p->rotation[2]);
        }
#endif
        fprintf(out,"LIVE_AFTER_OVERLAP frame=%u tick=%u player=%.9g,%.9g,%.9g not_displayed_actor_state=1\n",frame,l->pl.logic_tick,l->pl.x,l->pl.y,l->pl.z);
        for(int i=0;i<l->npcs.count;i++){const Ped *p=l->npcs.p+i;if(p->active)fprintf(out,"LIVE_PED id=%d type=%d model=%d list=%d xyz=%.9g,%.9g,%.9g yaw=%.9g motion=%d animation_frame=%.9g visible=%d near=%d opacity=%.9g\n",i,p->type,p->pmodel,p->list,p->x,p->y,p->z,p->yaw,p->anim,p->frame,p->visible,p->near,p->opacity);}
        AudioMeProfile me;MusicProfile music;StreamProfile stream;audio_me_profile_read(&me);audio_music_profile(&music);stream_profile(&stream);
        fprintf(out,"AUDIO_POST_TRIGGER enabled=%d jobs=%u timeouts=%u fallbacks=%u quarantined=%u underruns=%u io_error=%d thread_error=%d open_failures=%u\n",me.enabled,me.jobs,me.timeouts,me.fallbacks,me.quarantined,music.underruns,stream.io_error,stream.thread_error,stream.open_failures);
        fprintf(out,"STREAM_POST_TRIGGER active=%d suspended=%d buffers=%u read_us=%u decode_us=%u max_read_us=%u max_decode_us=%u queued_frames=%u reader_priority=%u\n",stream.active,stream.suspended,stream.published_buffers,stream.read_us,stream.decode_us,stream.max_read_us,stream.max_decode_us,stream.queued_frames,stream.reader_priority);
        fprintf(out,"END complete=1\n");if(fflush(out) || ferror(out)){ok=0;report_errno=errno;}if(fclose(out)){ok=0;report_errno=errno;}
    }
    if(shot_result!=512*272*4)ok=0;
    int sync_result=sceIoSync("ms0:",0);if(sync_result<0)ok=0;
    runtime_profile_dump("spike");
    runtime_log("SPIKE_CAPTURE saved=%d frame=%u overlap_frame=%u present_us=%u report=%s screenshot=%s sync_result=%d report_errno=%d shot_result=%d shot_stage=%s\n",ok,d->frame.frame,frame,sample.present_us,report,shot,sync_result,report_errno,shot_result,render_capture_status.stage ? render_capture_status.stage:"not_attempted");runtime_log_flush();
    sceIoSync("ms0:",0);
    if(JGR_VIEW_CAPTURE) {
        view_capture.last_slot=slot;view_capture.last_ok=ok;
        stage_city_profile_mode(0);chars_actor_timing_mode(0);
        audio_pause_music(0);
        spike_capture_init(&spike_capture,1);spike_pending=(SpikeDetail){0};
        /* Exclude disk I/O and the already-advanced overlap frame. The main
           loop starts a fresh clock without replaying this frame's logic. */
        gfx_note_resume(sceKernelGetSystemTimeLow());return 2;
    }
    /* Evidence is saved before this status screen consumes renderer masks. */
    gfx_begin();gfx_clear(0xff000000);gfx_mode2d();
    font_draw(14,70,2,0xffffffff,ok ? "20FPS FRAME CAPTURED":"CAPTURE WRITE FAILED");
    font_draw(14,110,1,0xffffffff,report);font_draw(14,140,1,0xffffffff,"GAMEPLAY FROZEN. HOME TO QUIT.");
    font_draw(14,160,1,0xffffffff,"THEN CONNECT USB FOR ANALYSIS.");gfx_end_vsync(0);gfx_wait_idle();
    unsigned held=sceKernelGetSystemTimeLow();
    while(running){hang_mark(HANG_DIAGNOSTIC);sceKernelDelayThreadCB(20000);
        if(spike_fixture && sceKernelGetSystemTimeLow()-held>=9000000u)exit_callback(0,0,NULL);}
    return 1;
}
#undef SPIKE_WORDS
