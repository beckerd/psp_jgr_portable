#if JGR_SHADOW_COST
static void runtime_shadow_cost_dump(const char *reason)
{
    for(unsigned stage=0;stage<SHADOW_COST_STAGES;stage++)for(unsigned gameplay=0;gameplay<2;gameplay++) {
        ShadowCostTotal t;shadow_cost_snapshot(stage,gameplay,&t);if(!t.frames)continue;
        const char *scope=gameplay?"gameplay":"non_gameplay";double scale=t.samples?.001/t.samples:0;
        const uint64_t *p=t.phase_us,*w=t.work;
        runtime_log("SHADOW_COST reason=%s stage=%u scope=%s frames=%u sampled=%u period=%u character_mask=%04x prepare_ms=%.3f submit_cpu_ms=%.3f max_prepare_ms=%.3f errors=%u instrumentation_included=1 gpu_time_included=0\n",
            reason,stage,scope,t.frames,t.samples,SHADOW_COST_PERIOD,t.characters,t.prepare_us*scale,
            (p[SC_WORLD_SUBMIT]+p[SC_ACTOR_SUBMIT])*scale,t.max_prepare_us*.001,t.errors);
        runtime_log("SHADOW_COST_PREP stage=%u scope=%s city_cull_ms=%.3f city_transform_ms=%.3f player_setup_ms=%.3f player_pose_ms=%.3f player_transform_bounds_ms=%.3f volume_ms=%.3f other_ms=%.3f exclusive=1\n",
            stage,scope,p[SC_CITY_CULL]*scale,p[SC_CITY_TRANSFORM]*scale,p[SC_PLAYER_SETUP]*scale,
            p[SC_PLAYER_POSE]*scale,p[SC_PLAYER_TRANSFORM]*scale,p[SC_VOLUME]*scale,p[SC_OTHER]*scale);
        runtime_log("SHADOW_COST_CLIP stage=%u scope=%s city_clip_ms=%.3f player_clip_ms=%.3f city_packet_ms=%.3f player_packet_ms=%.3f world_submit_ms=%.3f actor_submit_ms=%.3f exclusive=1 receiver_mark_calls_timed=0\n",
            stage,scope,p[SC_CITY_CLIP]*scale,p[SC_PLAYER_CLIP]*scale,p[SC_CITY_PACKET]*scale,p[SC_PLAYER_PACKET]*scale,
            p[SC_WORLD_SUBMIT]*scale,p[SC_ACTOR_SUBMIT]*scale);
        runtime_log("SHADOW_COST_OBSERVER stage=%u scope=%s phase_clock_reads=%llu calibration_clock_reads=%llu mean_clock_interval_us=%.3f estimated_clock_ms=%.3f storage_bytes=%u overhead_estimate_only=1 overhead_subtracted=0 includes_preemption=1 since_checkpoint=1\n",
            stage,scope,(unsigned long long)t.clock_reads,(unsigned long long)t.samples*9,
            t.samples?(double)t.calibration_us/(t.samples*8.):0,t.clock_estimate_us*scale,shadow_cost_storage());
        runtime_log("SHADOW_COST_WORK stage=%u scope=%s city_tests=%llu sector_rejected=%llu city_frustum_rejected=%llu city_vertices=%llu player_bones=%llu player_vertices=%llu player_frustum_rejected=%llu source_triangles=%llu sample_totals=1\n",
            stage,scope,(unsigned long long)w[SC_CITY_TESTS],(unsigned long long)w[SC_SECTOR_REJECTS],
            (unsigned long long)w[SC_CITY_REJECTS],(unsigned long long)w[SC_CITY_VERTICES],
            (unsigned long long)w[SC_PLAYER_BONES],(unsigned long long)w[SC_PLAYER_VERTICES],
            (unsigned long long)w[SC_PLAYER_REJECTS],(unsigned long long)w[SC_VOLUME_TRIANGLES]);
        runtime_log("SHADOW_COST_INPUT stage=%u scope=%s meshes=%llu vertices=%llu triangles=%llu sample_totals=1\n",
            stage,scope,(unsigned long long)w[SC_CAPTURE_MESHES],(unsigned long long)w[SC_CAPTURE_VERTICES],(unsigned long long)w[SC_CAPTURE_TRIANGLES]);
        const uint64_t *c=t.calls;
        runtime_log("SHADOW_COST_CALLS stage=%u scope=%s city_cull=%llu city_transform=%llu player_setup=%llu player_pose=%llu player_transform_bounds=%llu volume=%llu other=%llu unit=timed_intervals sample_totals=1\n",
            stage,scope,(unsigned long long)c[SC_CITY_CULL],(unsigned long long)c[SC_CITY_TRANSFORM],(unsigned long long)c[SC_PLAYER_SETUP],
            (unsigned long long)c[SC_PLAYER_POSE],(unsigned long long)c[SC_PLAYER_TRANSFORM],(unsigned long long)c[SC_VOLUME],(unsigned long long)c[SC_OTHER]);
        runtime_log("SHADOW_COST_CLIP_CALLS stage=%u scope=%s city_clip=%llu player_clip=%llu city_packet=%llu player_packet=%llu world_submit=%llu actor_submit=%llu unit=timed_intervals sample_totals=1\n",
            stage,scope,(unsigned long long)c[SC_CITY_CLIP],(unsigned long long)c[SC_PLAYER_CLIP],(unsigned long long)c[SC_CITY_PACKET],
            (unsigned long long)c[SC_PLAYER_PACKET],(unsigned long long)c[SC_WORLD_SUBMIT],(unsigned long long)c[SC_ACTOR_SUBMIT]);
        const ShadowCostFrame *f=&t.worst;const unsigned *d=f->phase_us;
        runtime_log("SHADOW_COST_WORST stage=%u scope=%s frame=%u character=%u prepare_us=%u city_cull_us=%u city_transform_us=%u player_setup_us=%u pose_us=%u player_transform_bounds_us=%u volume_us=%u other_us=%u unit=us\n",
            stage,scope,f->frame,f->character,f->prepare_us,d[SC_CITY_CULL],d[SC_CITY_TRANSFORM],d[SC_PLAYER_SETUP],
            d[SC_PLAYER_POSE],d[SC_PLAYER_TRANSFORM],d[SC_VOLUME],d[SC_OTHER]);
        runtime_log("SHADOW_COST_WORST_CLIP stage=%u scope=%s frame=%u city_clip_us=%u player_clip_us=%u city_packet_us=%u player_packet_us=%u world_submit_us=%u actor_submit_us=%u selection=max_prepare unit=us\n",
            stage,scope,f->frame,d[SC_CITY_CLIP],d[SC_PLAYER_CLIP],d[SC_CITY_PACKET],d[SC_PLAYER_PACKET],d[SC_WORLD_SUBMIT],d[SC_ACTOR_SUBMIT]);
    }
}
#else
#define runtime_shadow_cost_dump(reason) ((void)0)
#endif
