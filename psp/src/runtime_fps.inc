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
    const uint64_t *c=t->cpu_us;
    runtime_log("FPS_CPU_LOGIC kind=%s reason=%s stage=%u serial=%u other_ms=%.3f player_ms=%.3f rivals_ms=%.3f npcs_ms=%.3f mission_ms=%.3f cans_ms=%.3f gangs_ms=%.3f\n",
        kind,reason,stage,serial,c[LOGIC_OTHER]*per_frame,c[LOGIC_PLAYER]*per_frame,c[LOGIC_RIVALS]*per_frame,
        c[LOGIC_NPCS]*per_frame,c[LOGIC_MISSION]*per_frame,c[LOGIC_CANS]*per_frame,c[LOGIC_GANGS]*per_frame);
    const uint64_t *p=t->player_us;
    runtime_log("FPS_TRAFFIC_ME kind=%s reason=%s stage=%u serial=%u wait_ms=%.3f jobs=%u fallbacks=%u detail_fallbacks=%u late=%u prefetched=%u invalidated=%u blocking=0 wait_scope=poll_cache wait_subset_of_traffic=1\n",
        kind,reason,stage,serial,t->traffic_wait_us*per_frame,t->traffic_jobs,t->traffic_fallbacks,t->traffic_detail_fallbacks,t->traffic_late,t->traffic_prefetched,t->traffic_invalidated);
    runtime_log("FPS_CPU_PLAYER kind=%s reason=%s stage=%u serial=%u remainder_ms=%.3f npc_wait_ms=%.3f world_ms=%.3f traffic_ms=%.3f prop_contacts_ms=%.3f vehicle_contacts_ms=%.3f camera_ms=%.3f audio_ms=%.3f ticks=%u tick_frames=%u ticks_per_frame=%.3f zero_tick_frames=%u multi_tick_frames=%u max_ticks=%u\n",
        kind,reason,stage,serial,p[FPS_PLAYER_REMAINDER]*per_frame,p[FPS_PLAYER_NPC_WAIT]*per_frame,
        p[FPS_PLAYER_WORLD]*per_frame,p[FPS_PLAYER_TRAFFIC]*per_frame,p[FPS_PLAYER_PROP_CONTACTS]*per_frame,
        p[FPS_PLAYER_VEHICLE_CONTACTS]*per_frame,p[FPS_PLAYER_CAMERA]*per_frame,p[FPS_PLAYER_AUDIO]*per_frame,
        t->player_ticks,t->player_tick_frames,t->player_tick_frames ? (double)t->player_ticks/t->player_tick_frames:0.,
        t->player_zero_tick_frames,t->player_multi_tick_frames,t->player_max_ticks);
    c+=FPS_CPU_DRAW;
    runtime_log("FPS_CPU_DRAW kind=%s reason=%s stage=%u serial=%u other_ms=%.3f sky_ms=%.3f city_ms=%.3f props_ms=%.3f actors_ms=%.3f effects_ms=%.3f hud_ms=%.3f tags_ms=%.3f\n",
        kind,reason,stage,serial,c[GFX_OTHER]*per_frame,c[GFX_SKY]*per_frame,c[GFX_STAGE]*per_frame,c[GFX_PROPS]*per_frame,
        c[GFX_ACTORS]*per_frame,c[GFX_EFFECTS]*per_frame,c[GFX_HUD]*per_frame,c[GFX_TAGS]*per_frame);
    const uint64_t *o=t->prop_us;
    runtime_log("FPS_CPU_PROPS kind=%s reason=%s stage=%u serial=%u remainder_ms=%.3f placed_ms=%.3f traffic_draw_ms=%.3f doors_barriers_ms=%.3f other_scenery_ms=%.3f combat_ms=%.3f subset_of=props_ms\n",
        kind,reason,stage,serial,o[FPS_PROP_REMAINDER]*per_frame,o[FPS_PROP_PLACED]*per_frame,
        o[FPS_PROP_TRAFFIC]*per_frame,o[FPS_PROP_DOORS_BARRIERS]*per_frame,
        o[FPS_PROP_OTHER_SCENERY]*per_frame,o[FPS_PROP_COMBAT]*per_frame);
    c=t->cpu_us;
    runtime_log("FPS_CPU_CROWD kind=%s reason=%s stage=%u serial=%u city_prepare_ms=%.3f proxies_ms=%.3f occlusion_ms=%.3f pose_prepare_ms=%.3f ped_queue_ms=%.3f npc_draw_ms=%.3f ped_submit_ms=%.3f ped_drawn=%u city_triangles=%u sky_me=%u sky_cpu=%u\n",
        kind,reason,stage,serial,c[FPS_CPU_CITY_PREP]*per_frame,c[FPS_CPU_PED_PROXIES]*per_frame,
        c[FPS_CPU_PED_OCCLUSION]*per_frame,c[FPS_CPU_POSE_PREP]*per_frame,c[FPS_CPU_PED_QUEUE]*per_frame,
        c[FPS_CPU_NPC_DRAW]*per_frame,c[FPS_CPU_PED_SUBMIT]*per_frame,t->ped_drawn,t->city_triangles,t->sky_drawn,t->sky_cpu);
}
static void runtime_fps_window(const char *kind,const char *reason,const FpsProfileWindow *w)
{
    runtime_fps_line(kind,reason,w->stage,w->serial,&w->total);
    const FpsProfileScene *s=&w->worst_scene;
    runtime_log("FPS_SCENE kind=%s reason=%s stage=%u serial=%u sample=worst_presented_frame frame=%u zone=%d pos=%.2f,%.2f,%.2f eye=%.2f,%.2f,%.2f forward_xz=%.4f,%.4f\n",
        kind,reason,w->stage,w->serial,s->frame,s->zone,s->position[0],s->position[1],s->position[2],
        s->eye[0],s->eye[1],s->eye[2],s->forward_x,s->forward_z);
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
    runtime_log("FPS_CAPTURE reason=%s cumulative=1 stage0=all_gameplay windows=%u omitted_windows=%u boundary_intervals_excluded=1 render_wait_subset_of_ped_wait=1 cpu_scope=submitted_frame_wall cpu_phases_disjoint=1 cpu_includes_me_wait=1 presentation_overlaps_next_logic=1 slow_windows=4 player_detail_subset=player_ms player_ticks_scope=player_bucket prop_detail_subset=props_ms prop_detail_disjoint=1\n",reason,count,omitted);
    for(unsigned stage=0;stage<FPS_PROFILE_STAGES;stage++) {
        fps_profile_total(stage,&t);if(t.frames)runtime_fps_line("SUMMARY",reason,stage,count,&t);
    }
    if(first<=dumped_serial)first=dumped_serial+1;
    for(unsigned serial=first;serial<=count;serial++) {
        FpsProfileWindow w;if(fps_profile_window(serial,&w))runtime_fps_window("WINDOW",reason,&w);
    }
    for(unsigned i=0;i<FPS_PROFILE_SLOW_WINDOWS;i++) {
        FpsProfileWindow w;
        if(fps_profile_slow_window(i,&w) && w.serial<first)runtime_fps_window("SLOW_WINDOW",reason,&w);
    }
    fps_profile_total(0,&t);dumped_frames=t.frames;dumped_serial=count;
    SkyMeProfile sky;sky_me_profile(&sky);
    runtime_log("SKY_ME reason=%s all_states=1 nonblocking=1 submitted=%u drawn=%u late=%u busy=%u unavailable=%u cancelled=%u overflow=%u cpu_draws=%u\n",
        reason,sky.submitted,sky.drawn,sky.late,sky.busy,sky.unavailable,sky.cancelled,sky.overflow,sky.cpu_draws);
    unsigned visual[8];chars_me_pipeline_profile(visual);
    runtime_log("ME_VISUAL_PIPELINE reason=%s bytes=%u ped_queued=%u actor_queued=%u ped_drawn=%u actor_drawn=%u misses=%u cancels=%u busy_frames=%u max_age_frames=1\n",
        reason,visual[0],visual[1],visual[2],visual[3],visual[4],visual[5],visual[6],visual[7]);
    unsigned ticks[5];npcs_me_tick_profile(ticks);
    runtime_log("ME_NPC_TICKS reason=%s batches=%u ticks=%u independent_people_ticks=%u dependent_cpu_people_ticks=%u forced_flushes=%u\n",
        reason,ticks[0],ticks[1],ticks[2],ticks[3],ticks[4]);
    CharTrafficReuseProfile traffic;chars_traffic_reuse_totals(&traffic);
    runtime_log("TRAFFIC_RENDER_REUSE reason=%s all_states=1 local_built=%u local_reused=%u evictions=%u state_draws=%u\n",
        reason,traffic.built,traffic.reused,traffic.evicted,traffic.state_draws);
    TrafficDrawProfile draw;traffic_draw_totals(&draw);
    runtime_log("TRAFFIC_DRAW reason=%s scope=since_profile_reset max_distance=%.0f frames=%u candidates=%u distance_rejected=%u source_rejected=%u frustum_rejected=%u close_kept=%u drawn=%u near=%u far=%u posed_bones=%u triangles=%u\n",
        reason,(double)TRAFFIC_DRAW_DISTANCE,draw.frames,draw.candidates,draw.distance_rejected,
        draw.source_rejected,draw.frustum_rejected,draw.close_kept,draw.drawn,draw.near_drawn,
        draw.far_drawn,draw.posed_bones,draw.triangles);
    StagePrepareProfile city;stage_prepare_totals(&city);
    runtime_log("CITY_PREP reason=%s all_states=1 frames=%u source_builds=%u source_hits=%u source_candidates=%u survivors=%u source_fallbacks=%u survivor_fallbacks=%u early_rejected=%u avoided_batches=%u\n",
        reason,city.frames,city.source_builds,city.source_hits,city.source_candidates,city.survivors,
        city.source_fallbacks,city.survivor_fallbacks,city.early_rejected,city.avoided_batches);
#else
    (void)reason;
#endif
}
