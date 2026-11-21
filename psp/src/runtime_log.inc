/* Main-thread logging: no Memory Stick writes while normal play runs. */
#include "deferred_log.h"
#include "release_report.h"
static DeferredLog runtime_log_queue;
static int runtime_log_deferred,runtime_verbose;
static unsigned runtime_log_appends;
static int runtime_log_disk(void *context,const void *data,unsigned bytes)
{
    int fd=*(const int *)context;
    if(!spike_enabled)return sceIoWrite(fd,data,bytes);
    unsigned start=sceKernelGetSystemTimeLow();int result=sceIoWrite(fd,data,bytes);
    spike_log_us+=sceKernelGetSystemTimeLow()-start;spike_log_calls++;
    if(result>0 && (unsigned)result<=bytes)spike_log_bytes+=(unsigned)result;
    if(result<0 || (unsigned)result!=bytes)spike_log_errors++;
    return result;
}
static void runtime_log_drain(void)
{
    if(runtime_log_deferred || logfd<0)return;
    unsigned phase=hang_mark(HANG_LOG_IO);
    deferred_log_drain(&runtime_log_queue,runtime_log_disk,&logfd);
    hang_mark(phase);
}
static int runtime_log_write(int fd,const void *data,unsigned bytes)
{
    /* Failure history is independent of disk availability and queue overflow. */
    if(fd==logfd)release_report_log(data,bytes);
    if(fd<0 || fd!=logfd)return -1;
    if(!runtime_log_deferred && bytes>deferred_log_space(&runtime_log_queue))runtime_log_drain();
    int result=deferred_log_append(&runtime_log_queue,data,bytes);
    if(runtime_log_deferred)runtime_log_appends++;
    else runtime_log_drain();
    return result;
}
static char *log_batch;
static unsigned log_batch_used;
#define LOG_BATCH_SIZE 4096
static void runtime_log_flush(void)
{
    if(log_batch_used){unsigned phase=hang_mark(HANG_LOG_IO);runtime_log_write(logfd,log_batch,log_batch_used);hang_mark(phase);}
    log_batch_used=0;runtime_log_drain();
}
static void runtime_log(const char *format,...)
{
    char text[512];va_list args;va_start(args,format);int n=vsnprintf(text,sizeof text,format,args);va_end(args);
    if(n<=0)return;
    unsigned length=n<(int)sizeof text ? n:sizeof text-1;
    if(n>=(int)sizeof text)text[length-1]='\n';
    if(log_batch) {
        if(log_batch_used+length>LOG_BATCH_SIZE)runtime_log_flush();
        memcpy(log_batch+log_batch_used,text,length);log_batch_used+=length;
    } else {unsigned phase=hang_mark(HANG_LOG_IO);runtime_log_write(logfd,text,length);hang_mark(phase);}
}

#include "shadow_cost_log.inc"
/* Aggregate the world pass after clipping. Worker completion alone cannot
   establish that either kind of shadow reached the GE in a given lesson. */
static struct {unsigned frames,city,skater,cpu;} gum_shadow_draws[6];
static void gum_shadow_record(unsigned record,unsigned drawn,int cpu)
{
    if(record>=6)return;
    gum_shadow_draws[record].frames++;
    gum_shadow_draws[record].city+=(drawn&SHADOW_DRAWN_CITY)!=0;
    gum_shadow_draws[record].skater+=(drawn&SHADOW_DRAWN_SKATER)!=0;
    gum_shadow_draws[record].cpu+=cpu!=0;
}
/* Explicit safe points only: diagnostics have already latched their times;
   normal shutdown has stopped producing gameplay frames. Overflow never
   forces I/O. Losses are reported, rather than silently growing the buffer. */
static void runtime_log_checkpoint(const char *reason)
{
    fps_profile_break(); /* safe-point I/O must never count as a gameplay frame */
    if(logfd<0)return; /* Neither queued text nor loss notices were delivered. */
    runtime_log_flush();
    unsigned queued=runtime_log_queue.used;
    runtime_log_deferred=0;runtime_log_drain();
    if(runtime_log_queue.used)return; /* retain the suffix for a later retry */
    unsigned bytes=runtime_log_queue.dropped_bytes,messages=runtime_log_queue.dropped_messages;
    runtime_log("LOG_DEFERRED reason=%s queued_bytes=%u remaining_bytes=0 dropped_bytes=%u dropped_messages=%u deferred_calls=%u capacity=%u\n",
        reason,queued,bytes,messages,runtime_log_appends,DEFERRED_LOG_CAPACITY);
    /* A caller may still own a formatting batch. Its loss notice must reach
       the queue/disk before an empty queue can prove delivery. */
    if(log_batch_used)runtime_log_flush();
    if(!runtime_log_queue.used)deferred_log_ack_drops(&runtime_log_queue,bytes,messages);
    runtime_fps_dump(reason);
    FpsMissionPacing pacing;fps_take_motion_pacing(pacing);
    for(int mission=FPS_MOTION_GUM_THIRD;mission<FPS_MOTION_COUNT;mission++) {
        const int gum=mission==FPS_MOTION_GUM_THIRD;
        const char *prefix=gum ? "GUM":"SHIBUYA";
        for(int i=0;i<2;i++) {
            const FpsMotionPacing *p=&pacing[mission][i];if(!p->frames)continue;
            runtime_log("%s_FRAME_PACING reason=%s mission=%s set=%d motion=%s frames=%u vblanks=%u two=%u three=%u four_plus=%u\n",
                prefix,reason,gum ? "S1M11":"S1M01",gum ? 2:0,i ? "moving":"still",p->frames,p->vblanks,p->two,p->three,p->four_or_more);
            if(p->samples)
                runtime_log("%s_FRAME_WORK reason=%s motion=%s samples=%u avg_before_ge_fence_us=%u avg_ge_fence_wait_us=%u avg_to_submit_us=%u\n",
                    prefix,reason,i ? "moving":"still",p->samples,(unsigned)(p->before_fence_us/p->samples),
                    (unsigned)(p->fence_wait_us/p->samples),(unsigned)(p->submit_us/p->samples));
            for(unsigned late=0;late<2;late++) {
                const FpsShadowPacing *s=&p->shadow[late];
                if(!s->samples)continue;
                runtime_log("SHIBUYA_SHADOW_PACING reason=%s motion=%s missed_30=%u samples=%u before_fence_us=%u fence_wait_us=%u shadow_cpu_us=%u world_tri=%u receiver_tri=%u retained_city_vertices=%u\n",
                    reason,i?"moving":"still",late,s->samples,(unsigned)(s->before_fence_us/s->samples),
                    (unsigned)(s->fence_wait_us/s->samples),(unsigned)(s->shadow_cpu_us/s->samples),
                    (unsigned)(s->world_triangles/s->samples),(unsigned)(s->receiver_triangles/s->samples),
                    (unsigned)(s->retained_city_vertices/s->samples));
            }
        }
    }
    runtime_shadow_cost_dump(reason);
    for(unsigned r=0;r<6;r++)if(gum_shadow_draws[r].frames)
        runtime_log("GUM_SHADOW_DRAW reason=%s record=%u frames=%u city_frames=%u skater_frames=%u cpu_frames=%u since_checkpoint=1\n",
            reason,r,gum_shadow_draws[r].frames,gum_shadow_draws[r].city,gum_shadow_draws[r].skater,gum_shadow_draws[r].cpu);
    memset(gum_shadow_draws,0,sizeof gum_shadow_draws);
#if !JGR_DIAGNOSTICS
    {LevelShadowProfile shadow;level_shadow_draw_profile(&shadow);
#if JGR_FPS_SUMMARY
     float scale=shadow.timed_frames?.001f/shadow.timed_frames:0;
     runtime_log("SHADOW_SUMMARY reason=%s frames=%u sampled=%u period=32 prepare_sample_ms=%.3f submit_cpu_sample_ms=%.3f city=%u player=%u triangles=%u draws=%u max_packet_bytes=%u actor_passes_skipped=%u overflow=%u selective_meshes=%u retained_triangles=%u detailed_cpu=%d scope=level_render_including_intros since_checkpoint=1 gpu_time_included=0\n",
         reason,shadow.frames,shadow.timed_frames,shadow.prepare_us*scale,shadow.submit_us*scale,
         shadow.city_meshes,shadow.player_meshes,shadow.triangles,shadow.draws,shadow.bytes,shadow.actor_skips,shadow.overflow,shadow.selective_meshes,shadow.retained_triangles,JGR_SHADOW_COST);
     runtime_log("SHADOW_SUBMISSIONS reason=%s world_ge_triangles=%u receiver_ge_triangles=%u resolve_sprites=%u stencil_clears=%u offscreen_packet_triangles=%u since_checkpoint=1\n",
         reason,shadow.world_triangles,shadow.receiver_triangles,shadow.resolve_sprites,shadow.stencil_clears,shadow.offscreen_triangles);
#else
     if(pacing[FPS_MOTION_SHIBUYA_FIRST][0].frames || pacing[FPS_MOTION_SHIBUYA_FIRST][1].frames)
         runtime_log("SHIBUYA_SHADOW_DRAW reason=%s frames=%u world_triangles=%u receiver_triangles=%u draws=%u scope=level_render_including_intros since_checkpoint=1\n",
             reason,shadow.frames,shadow.world_triangles,shadow.receiver_triangles,shadow.draws);
#endif
    }
#endif
    {ShadowFrameStats sh;shadow_frame_stats(&sh);
     if(pacing[FPS_MOTION_SHIBUYA_FIRST][0].frames || pacing[FPS_MOTION_SHIBUYA_FIRST][1].frames)
         runtime_log("SHIBUYA_SHADOW_WORKER reason=%s city_submitted=%u city_ready=%u city_ready_by_refresh=%u unavailable=%u no_memory=%u busy=%u overflow=%u since_checkpoint=1\n",
             reason,sh.city_submitted,sh.city_ready,sh.city_ready_by_refresh,sh.unavailable,sh.no_memory,sh.busy,sh.overflow);
     if(sh.partition_requested || sh.partition_ready)
         runtime_log("TUTORIAL_SHADOW_JOBS reason=%s requested=%u admitted=%u completed=%u since_checkpoint=1\n",
             reason,sh.partition_requested,sh.partition_admitted,sh.partition_ready);
#if JGR_FPS_SUMMARY && !JGR_DIAGNOSTICS
     runtime_log("SHADOW_ME reason=%s submitted=%u ready=%u late=%u busy=%u unavailable=%u overflow=%u no_memory=%u empty=%u held=%u blank=%u expired=%u cancelled=%u max_age=%u storage_limited=%u period=%u ready_by_refresh=%u max_ready_age=%u since_checkpoint=1\n",
         reason,sh.submitted,sh.ready,sh.late,sh.busy,sh.unavailable,sh.overflow,sh.no_memory,sh.empty,
         sh.held,sh.blank,sh.expired,sh.cancelled,sh.max_age,sh.storage_limited,SHADOW_ACTOR_REFRESH_FRAMES,
         sh.ready_by_refresh,sh.max_ready_age);
     runtime_log("SHADOW_REFRESH reason=%s city_period=%u city_submitted=%u city_ready=%u city_ready_by_refresh=%u city_held=%u city_blank=%u city_filtered_ranges=%u city_all_filtered=%u actor_period=%u actor_submitted=%u actor_ready=%u actor_ready_by_refresh=%u actor_blank=%u actor_draw_age0=%u actor_draw_age1=%u actor_draw_age2plus=%u actor_draw_max_age=%u since_checkpoint=1\n",
         reason,SHADOW_CITY_REFRESH_FRAMES,sh.city_submitted,sh.city_ready,sh.city_ready_by_refresh,
         sh.city_held,sh.city_blank,sh.city_filtered,sh.city_all_filtered,SHADOW_ACTOR_REFRESH_FRAMES,
         sh.actor_submitted,sh.actor_ready,sh.actor_ready_by_refresh,sh.actor_blank,
         sh.actor_draw_age0,sh.actor_draw_age1,sh.actor_draw_age2plus,sh.actor_draw_max_age);
#endif
    }
#if JGR_FPS_SUMMARY || JGR_CITY_PLAN_PROBE
    {unsigned work[6];stage_city_plan_totals(work);
     runtime_log("CITY_PLAN_TOTALS reason=%s lookups=%u hits=%u builds=%u build_classifications=%u indices=%u failures=%u lifetime=1 includes_probe=1\n",
         reason,work[0],work[1],work[2],work[3],work[4],work[5]);}
#endif
#if JGR_FPS_SUMMARY
    /* Snapshot existing counters only after gameplay timing stops. Include
       every Stage draw path (city and scenery), so partial-plan work cannot
       hide work shifted to/from the full fallback. These are counts, not
       timings: no new clocks, per-frame sampling, counter updates or resets.
       clip_candidates includes screen rejects; clipped_vertices also counts
       GPU vertices replayed without CPU clipping. Keep each line below the
       logger's 512-byte buffer even with ten-digit unsigned counters. */
    {StageProfile work;stage_profile_totals(&work);
     runtime_log("STAGE_RENDER_TOTALS reason=%s fast_triangles=%u tested_triangles=%u rejected_triangles=%u clip_candidates=%u clipped_vertices=%u draws=%u scope=stage_renderer all_states=1 since_reset=1\n",
         reason,work.fast_triangles,work.tested_triangles,work.rejected_triangles,
         work.clipped_triangles,work.clipped_vertices,work.draw_calls);
     runtime_log("STAGE_VERTEX_TOTALS reason=%s guard_classifications=%u scalar_subset=%u clip_reject_tests=%u clip_reject_hits=%u cached_calls=%u joined_draws=%u material_calls=%u scope=stage_renderer all_states=1 since_reset=1\n",
         reason,work.classified_vertices,work.scalar_vertices,work.clip_reject_tests,work.clip_reject_hits,
         work.cached_calls,work.joined_draws,work.material_calls);
     runtime_log("STAGE_CULL_TOTALS reason=%s batch_tests=%u batch_rejects=%u group_tests=%u groups_inside=%u groups_outside=%u box_rejects=%u occlusion_tests=%u occlusion_rejects=%u scope=stage_renderer all_states=1 since_reset=1\n",
         reason,work.tested_batches,work.rejected_batches,work.tested_groups,work.accepted_groups,
         work.rejected_groups,work.box_rejected,work.occlusion_tests,work.occlusion_rejected);
     runtime_log("STAGE_PROP_TOTALS reason=%s candidates=%u sector_rejects=%u range_rejects=%u selected=%u prepared=%u prepare_hits=%u empty_passes=%u instance_draws=%u scope=stage_renderer all_states=1 since_reset=1\n",
         reason,work.prop_candidates,work.prop_sector_rejected,work.prop_range_rejected,work.prop_selected,
         work.prop_prepared,work.prop_prepare_hits,work.prop_empty_passes,work.prop_instance_draws);}
    {StagePrepareProfile work;stage_prepare_totals(&work);
     runtime_log("CITY_PREP_TOTALS reason=%s frames=%u source_builds=%u source_hits=%u source_candidates=%u survivors=%u source_fallbacks=%u survivor_fallbacks=%u early_rejected=%u avoided_batches=%u all_states=1 lifetime=1\n",
         reason,work.frames,work.source_builds,work.source_hits,work.source_candidates,work.survivors,
         work.source_fallbacks,work.survivor_fallbacks,work.early_rejected,work.avoided_batches);}
    {StageDistanceProfile work;stage_distance_totals(&work);
     runtime_log("CITY_DISTANCE_TOTALS reason=%s frames=%u object_tests=%u object_rejects=%u batch_tests=%u batch_rejects=%u avoided_batches=%u occluder_rejects=%u all_states=1 lifetime=1\n",
         reason,work.frames,work.object_tests,work.objects_rejected,work.batch_tests,
         work.batches_rejected,work.avoided_batches,work.occluders_rejected);}
    {unsigned work[6];stage_prepare_reuse_totals(work);
     runtime_log("CITY_PREP_REUSE_TOTALS reason=%s requests=%u hits=%u builds=%u invalidations=%u reused_objects=%u reused_entries=%u all_states=1 lifetime=1\n",
         reason,work[0],work[1],work[2],work[3],work[4],work[5]);}
    {unsigned work[6];stage_frustum_totals(work);
     runtime_log("CITY_FRUSTUM_TOTALS reason=%s frames=%u object_queries=%u object_reject_hits=%u group_queries=%u group_hits=%u invalidations=%u all_states=1 lifetime=1\n",
         reason,work[0],work[1],work[2],work[3],work[4],work[5]);}
    {unsigned work[8];stage_replay_totals(work);
     runtime_log("CITY_REPLAY_TOTALS reason=%s lookups=%u hits=%u captures=%u rejected_captures=%u stored_bytes=%u avoided_entries=%u avoided_triangle_tests=%u avoided_clip_candidates=%u all_states=1 lifetime=1\n",
         reason,work[0],work[1],work[2],work[3],work[4],work[5],work[6],work[7]);}
#endif
#if JGR_CITY_CHAIN_PROBE
    {unsigned chain[6];stage_chain_totals(chain);
     runtime_log("CITY_CHAIN_TOTALS reason=%s lookups=%u hits=%u builds=%u calls=%u batches=%u compiled_words=%u lifetime=1 includes_probe=1\n",
         reason,chain[0],chain[1],chain[2],chain[3],chain[4],chain[5]);}
#endif
#if JGR_CITY_PARTIAL
    {unsigned work[6];stage_partial_totals(work);
     runtime_log("CITY_PARTIAL_TOTALS reason=%s batches=%u source=%u certified=%u live=%u clips=%u vertices=%u lifetime=1 includes_probe=1\n",
         reason,work[0],work[1],work[2],work[3],work[4],work[5]);}
#endif
#if JGR_STATIC_PROPS || JGR_STATIC_PROP_PROBE
    {unsigned work[6];chars_static_props_totals(work);
     runtime_log("STATIC_PROP_TOTALS reason=%s direct_draws=%u vertices=%u readback_copy_bytes_saved=%u submission_copy_bytes_saved=%u published_bytes=%u allocation_fallbacks=%u lifetime=1 includes_probe=1\n",
         reason,work[0],work[1],work[2],work[3],work[4],work[5]);}
    {unsigned fast[4],me[6];chars_material_fast_totals(fast);chars_material_me_totals(me);
     runtime_log("PROP_PREPARED reason=%s passes=%u avoided_bones=%u batches=%u rejected=%u me_queued=%u me_imported=%u late_polls=%u busy=%u unavailable=%u cancelled=%u draw_waits=0 lifetime=1\n",
         reason,fast[0],fast[1],fast[2],fast[3],me[0],me[1],me[2],me[3],me[4],me[5]);}
    {unsigned work[3];kogane_house_visual_totals(work);
     runtime_log("KOGANE_PROP_CADENCE reason=%s period_frames=2 max_age_frames=1 changed=%u held=%u preparations=%u lifetime=1\n",
         reason,work[0],work[1],work[2]);}
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
    {unsigned order[4],palette[2];stage_material_order_totals(order);stage_palette_totals(palette);
     runtime_log("MATERIAL_TOTALS reason=%s sorted_frames=%u entries=%u runs_before=%u runs_after=%u bank_palette_uploads=%u bank_palette_bytes=%u lifetime=1 includes_probe=1\n",
         reason,order[0],order[1],order[2],order[3],palette[0],palette[1]);}
#endif
    {unsigned work[3];ge_writeback_range_totals(work);
     runtime_log("CITY_PUBLICATION reason=%s range_flushes=%u range_bytes=%u full_flushes=%u lifetime=1\n",reason,work[0],work[1],work[2]);}
    {unsigned work[2];audio_player_spatial_totals(work);
     runtime_log("PLAYER_SPATIAL reason=%s checks=%u skipped=%u lifetime=1\n",reason,work[0],work[1]);}
    runtime_log_flush(); /* a checkpoint must also drain FPS text in a batch */
}
