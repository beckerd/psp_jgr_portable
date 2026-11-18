/* Invoked only by safe log checkpoints. Gameplay only updates numeric RAM
   counters; neither formatting nor Memory Stick I/O happens per window. */
#if JGR_FPS_LOGGING
#if JGR_GRIND_FOCUS
static void runtime_grind_work(const char *reason)
{
    static unsigned dumped;unsigned count=grind_work_window_count();
    for(unsigned serial=dumped+1;serial<=count;serial++) {
        GrindWorkWindow w;if(!grind_work_window(serial,&w))continue;
        double scale=.001/w.frames;const unsigned *u=w.detail.us,*n=w.detail.work;
        runtime_log("GRIND_MOVING reason=%s serial=%u frames=%u first=%u last=%u zone=%d fps=%.3f cpu_ms=%.3f player_ms=%.3f camera_ms=%.3f city_prepare_ms=%.3f city_draw_ms=%.3f gangs_ms=%.3f ge_wait_ms=%.3f probe_excluded=1\n",
            reason,serial,w.frames,w.first,w.last,w.zone,1e6*w.frames/w.elapsed,w.cpu*scale,w.player*scale,w.camera*scale,w.prepare*scale,w.draw*scale,w.gangs*scale,w.ge*scale);
        runtime_log("GRIND_WORK serial=%u graph_ms=%.3f parent_ms=%.3f AI_ms=%.3f attached_ms=%.3f sign_queue_ms=%.3f sign_import_ms=%.3f ME_queued=%u ME_imported=%u ME_late=%u ME_busy=%u ME_unavailable=%u ME_vertices=%u CPU_vertices=%u CPU_bones=%u counters=window_totals\n",
            serial,u[0]*scale,u[1]*scale,u[2]*scale,u[3]*scale,u[4]*scale,u[5]*scale,n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7]);
        const GangCost *g=&w.detail.gang;
        if(g->frames) {
            double k=.001/g->frames;
            runtime_log("GRIND_GANG serial=%u sampled_frames=%u period=8 total_ms=%.3f navigation_ms=%.3f floor_ms=%.3f obstacle_ms=%.3f contact_ms=%.3f calls=%u,%u,%u,%u,%u unit=ms_per_sampled_frame children_subset_of_total=1\n",
                serial,g->frames,g->us[0]*k,g->us[1]*k,g->us[2]*k,g->us[3]*k,g->us[4]*k,g->calls[0],g->calls[1],g->calls[2],g->calls[3],g->calls[4]);
            for(unsigned i=0;i<8;i++)if(g->family[i].calls) {
                const GangCostFamily *f=g->family+i;
                runtime_log("GRIND_GANG_TYPE serial=%u kind=%d mode=%d ms=%.3f calls=%u member_ticks=%u sampled_frames=%u overflow=%u\n",
                    serial,f->key==~0u?-1:(int)(f->key>>8),f->key==~0u?-1:(int)(f->key&255),f->us*k,f->calls,f->members,g->frames,f->key==~0u);
            }
        }
    }
    dumped=count;
}
#endif
#if JGR_CITY_MOVEMENT_SAMPLES
static void runtime_fps_city_sample_line(const char *kind,const char *reason,const FpsCitySample *s)
{
    runtime_log("FPS_CITY_SAMPLE kind=%s reason=%s serial=%u stage=%u frame=%u zone=%d frame_us=%u cpu_us=%u player_us=%u prepare_us=%u draw_us=%u ge_wait_us=%u vblank_us=%u clock_reads=%u instrumentation_included=1\n",
        kind,reason,s->serial,s->stage,s->scene.frame,s->scene.zone,s->elapsed_us,s->cpu_us,s->player_us,
        s->prepare_us,s->draw_us,s->ge_us,s->vblank_us,s->clock_reads);
    const unsigned *d=s->phase_us,*n=s->phase_calls,*w=s->work;
    runtime_log("FPS_CITY_SAMPLE_PHASE serial=%u setup_us=%u source_us=%u frustum_us=%u occlusion_us=%u traversal_us=%u material_us=%u geometry_us=%u indices_us=%u submission_us=%u instance_us=%u exclusive=1\n",
        s->serial,d[0],d[1],d[2],d[3],d[4],d[5],d[6],d[7],d[8],d[9]);
    runtime_log("FPS_CITY_SAMPLE_CALLS serial=%u setup=%u source=%u frustum=%u occlusion=%u traversal=%u material=%u geometry=%u indices=%u submission=%u instance=%u\n",
        s->serial,n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7],n[8],n[9]);
    runtime_log("FPS_CITY_SAMPLE_WORK serial=%u draws=%u textures=%u fast_triangles=%u tested_triangles=%u clipped_vertices=%u classified_vertices=%u cached_calls=%u joined_draws=%u plan_queries=%u plan_hits=%u plan_builds=%u build_vertices=%u plan_indices=%u plan_failures=%u\n",
        s->serial,w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7],w[8],w[9],w[10],w[11],w[12],w[13]);
    runtime_log("FPS_CITY_SAMPLE_SCENE serial=%u pos=%.2f,%.2f,%.2f eye=%.2f,%.2f,%.2f forward_xz=%.4f,%.4f\n",
        s->serial,s->scene.position[0],s->scene.position[1],s->scene.position[2],
        s->scene.eye[0],s->scene.eye[1],s->scene.eye[2],s->scene.forward_x,s->scene.forward_z);
    const unsigned *m=s->clip;
    runtime_log("FPS_CITY_SAMPLE_CLIP serial=%u f32_hex=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
        s->serial,m[0],m[1],m[2],m[3],m[4],m[5],m[6],m[7],m[8],m[9],m[10],m[11],m[12],m[13],m[14],m[15]);
}
static void runtime_fps_city_samples(const char *reason)
{
    static unsigned dumped;
    unsigned count=fps_profile_city_sample_count();if(count==dumped)return;
    unsigned first=count>FPS_CITY_SAMPLE_RECENT ? count-FPS_CITY_SAMPLE_RECENT+1:1;
    unsigned omitted=first>dumped+1 ? first-dumped-1:0;
    runtime_log("FPS_CITY_SAMPLE_CAPTURE reason=%s count=%u period_frames=%u recent=%u slow=%u omitted=%u bytes=%u selection=periodic_gameplay slow_rank=city_prepare_plus_draw instrumentation_included=1\n",
        reason,count,FPS_CITY_SAMPLE_PERIOD,FPS_CITY_SAMPLE_RECENT,FPS_CITY_SAMPLE_SLOW,omitted,FPS_CITY_SAMPLE_BYTES);
    for(unsigned serial=first>dumped ? first:dumped+1;serial<=count;serial++) {
        FpsCitySample s;if(fps_profile_city_sample(serial,&s))runtime_fps_city_sample_line("RECENT",reason,&s);
    }
    for(unsigned i=0;i<FPS_CITY_SAMPLE_SLOW;i++) {
        FpsCitySample s;if(fps_profile_city_sample_slow(i,&s) && s.serial<first && s.serial>dumped)
            runtime_fps_city_sample_line("SLOW",reason,&s);
    }
    dumped=count;
}
#endif
static void runtime_fps_render_line(const char *kind,const char *reason,unsigned stage,unsigned serial,const FpsProfileTotal *t)
{
    double scale=t->frames ? .001/t->frames:0;
    const uint64_t *d=t->render_detail_us;const unsigned *n=t->render_detail_calls;
    uint64_t effects=0,city=0;
    for(unsigned i=0;i<FPS_RENDER_CITY_BASE;i++)effects+=d[i];
    for(unsigned i=0;i<CITY_PHASE_COUNT;i++)city+=d[FPS_RENDER_CITY_BASE+i];
    uint64_t effect_parent=t->cpu_us[FPS_CPU_DRAW+GFX_EFFECTS];
    uint64_t prep_parent=t->cpu_us[FPS_CPU_CITY_PREP],draw_parent=t->cpu_us[FPS_CPU_DRAW+GFX_STAGE];
    int effect_valid=effects<=effect_parent;
    int city_valid=t->city_profile_frames==t->frames && !t->city_profile_errors &&
        city==t->city_span_us[0]+t->city_span_us[1] && t->city_span_us[0]<=prep_parent && t->city_span_us[1]<=draw_parent;
    runtime_log("FPS_EFFECT_DRAW kind=%s reason=%s stage=%u serial=%u pickups_ms=%.3f player_fx_ms=%.3f rival_mist_ms=%.3f bubble_ms=%.3f world_arrows_ms=%.3f attached_arrows_ms=%.3f attached_paint_ms=%.3f other_ms=%.3f subset_of=effects_ms disjoint=1 valid=%d\n",
        kind,reason,stage,serial,d[0]*scale,d[1]*scale,d[2]*scale,d[3]*scale,d[4]*scale,d[5]*scale,d[6]*scale,
        (effect_valid ? effect_parent-effects:0)*scale,effect_valid);
    runtime_log("FPS_EFFECT_CALLS kind=%s reason=%s stage=%u serial=%u pickups=%u player_fx=%u rival_mist=%u bubble=%u world_arrows=%u attached_arrows=%u attached_paint=%u unit=scope_entries\n",
        kind,reason,stage,serial,n[0],n[1],n[2],n[3],n[4],n[5],n[6]);
    d+=FPS_RENDER_CITY_BASE;n+=FPS_RENDER_CITY_BASE;
    runtime_log("FPS_CITY_DETAIL kind=%s reason=%s stage=%u serial=%u setup_ms=%.3f source_ms=%.3f frustum_ms=%.3f occlusion_ms=%.3f traversal_ms=%.3f material_ms=%.3f geometry_ms=%.3f indices_ms=%.3f submission_ms=%.3f instance_ms=%.3f outside_ms=%.3f subset_of=city_prepare_ms+city_ms disjoint=1 valid=%d\n",
        kind,reason,stage,serial,d[CITY_SETUP]*scale,d[CITY_SOURCE]*scale,d[CITY_FRUSTUM]*scale,
        d[CITY_OCCLUSION]*scale,d[CITY_TRAVERSAL]*scale,d[CITY_MATERIAL]*scale,d[CITY_GEOMETRY]*scale,
        d[CITY_INDICES]*scale,d[CITY_SUBMISSION]*scale,d[CITY_INSTANCE]*scale,
        (city<=prep_parent+draw_parent ? prep_parent+draw_parent-city:0)*scale,city_valid);
    runtime_log("FPS_CITY_PROFILE kind=%s reason=%s stage=%u serial=%u prepare_ms=%.3f draw_ms=%.3f clock_reads=%llu profiled_frames=%u errors=%u\n",
        kind,reason,stage,serial,t->city_span_us[0]*scale,t->city_span_us[1]*scale,
        (unsigned long long)t->city_clock_reads,t->city_profile_frames,t->city_profile_errors);
    runtime_log("FPS_CITY_CALLS kind=%s reason=%s stage=%u serial=%u setup=%u source=%u frustum=%u occlusion=%u traversal=%u material=%u geometry=%u indices=%u submission=%u instance=%u unit=phase_entries\n",
        kind,reason,stage,serial,n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7],n[8],n[9]);
    const uint64_t *w=t->city_work;
    runtime_log("FPS_CITY_WORK kind=%s reason=%s stage=%u serial=%u draws=%llu texture_switches=%llu fast_triangles=%llu tested_triangles=%llu clipped_vertices=%llu classified_vertices=%llu cached_calls=%llu joined_draws=%llu unit=window_totals\n",
        kind,reason,stage,serial,(unsigned long long)w[0],(unsigned long long)w[1],
        (unsigned long long)w[2],(unsigned long long)w[3],(unsigned long long)w[4],
        (unsigned long long)w[5],(unsigned long long)w[6],(unsigned long long)w[7]);
    runtime_log("FPS_CITY_PLAN kind=%s reason=%s stage=%u serial=%u queries=%llu hits=%llu builds=%llu build_classifications=%llu indices=%llu failures=%llu unit=window_totals\n",
        kind,reason,stage,serial,(unsigned long long)w[FPS_CITY_PLAN_QUERIES],(unsigned long long)w[FPS_CITY_PLAN_HITS],
        (unsigned long long)w[FPS_CITY_PLAN_BUILDS],(unsigned long long)w[FPS_CITY_PLAN_VERTICES],
        (unsigned long long)w[FPS_CITY_PLAN_INDICES],(unsigned long long)w[FPS_CITY_PLAN_FAILURES]);
}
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
    const uint64_t *detail=t->player_detail_us;
    uint64_t core=0,camera=0;
    for(unsigned i=0;i<FPS_DETAIL_CAMERA_BODY;i++)core+=detail[i];
    for(unsigned i=FPS_DETAIL_CAMERA_BODY;i<FPS_PLAYER_DETAILS;i++)camera+=detail[i];
    int core_valid=core<=p[FPS_PLAYER_REMAINDER],camera_valid=camera<=p[FPS_PLAYER_CAMERA];
    runtime_log("FPS_PLAYER_CORE kind=%s reason=%s stage=%u serial=%u animation_ms=%.3f body_ms=%.3f ground_ms=%.3f effects_ms=%.3f water_ms=%.3f sound_ms=%.3f other_ms=%.3f subset_of=remainder_ms disjoint=1 valid=%d\n",
        kind,reason,stage,serial,detail[FPS_DETAIL_ANIMATION]*per_frame,detail[FPS_DETAIL_BODY]*per_frame,
        detail[FPS_DETAIL_GROUND]*per_frame,detail[FPS_DETAIL_EFFECTS]*per_frame,
        detail[FPS_DETAIL_WATER]*per_frame,detail[FPS_DETAIL_SOUND]*per_frame,
        (core_valid ? p[FPS_PLAYER_REMAINDER]-core:0)*per_frame,core_valid);
    runtime_log("FPS_PLAYER_CAMERA kind=%s reason=%s stage=%u serial=%u body_ray_ms=%.3f eye_ray_ms=%.3f ground_ray_ms=%.3f other_ms=%.3f subset_of=camera_ms disjoint=1 valid=%d\n",
        kind,reason,stage,serial,detail[FPS_DETAIL_CAMERA_BODY]*per_frame,
        detail[FPS_DETAIL_CAMERA_EYE]*per_frame,detail[FPS_DETAIL_CAMERA_GROUND]*per_frame,
        (camera_valid ? p[FPS_PLAYER_CAMERA]-camera:0)*per_frame,camera_valid);
    const unsigned *calls=t->player_detail_calls;
    runtime_log("FPS_PLAYER_CALLS kind=%s reason=%s stage=%u serial=%u animation=%u body=%u ground=%u effects=%u water=%u sound=%u camera_body=%u camera_eye=%u camera_ground=%u player_scope_ms_per_tick=%.3f ticks=%u\n",
        kind,reason,stage,serial,calls[FPS_DETAIL_ANIMATION],calls[FPS_DETAIL_BODY],calls[FPS_DETAIL_GROUND],
        calls[FPS_DETAIL_EFFECTS],calls[FPS_DETAIL_WATER],calls[FPS_DETAIL_SOUND],
        calls[FPS_DETAIL_CAMERA_BODY],calls[FPS_DETAIL_CAMERA_EYE],calls[FPS_DETAIL_CAMERA_GROUND],
        t->player_ticks ? t->cpu_us[LOGIC_PLAYER]*.001/t->player_ticks:0.,t->player_ticks);
    c+=FPS_CPU_DRAW;
    runtime_log("FPS_CPU_DRAW kind=%s reason=%s stage=%u serial=%u other_ms=%.3f sky_ms=%.3f city_ms=%.3f props_ms=%.3f actors_ms=%.3f effects_ms=%.3f hud_ms=%.3f tags_ms=%.3f\n",
        kind,reason,stage,serial,c[GFX_OTHER]*per_frame,c[GFX_SKY]*per_frame,c[GFX_STAGE]*per_frame,c[GFX_PROPS]*per_frame,
        c[GFX_ACTORS]*per_frame,c[GFX_EFFECTS]*per_frame,c[GFX_HUD]*per_frame,c[GFX_TAGS]*per_frame);
    const uint64_t *o=t->prop_us;
    uint64_t grind=o[FPS_PROP_GRIND_LIGHTS]+o[FPS_PROP_GRIND_LIFTS]+o[FPS_PROP_GRIND_SIGNS];
    runtime_log("FPS_CPU_PROPS kind=%s reason=%s stage=%u serial=%u remainder_ms=%.3f placed_ms=%.3f traffic_draw_ms=%.3f doors_barriers_ms=%.3f other_scenery_ms=%.3f combat_ms=%.3f subset_of=props_ms\n",
        kind,reason,stage,serial,o[FPS_PROP_REMAINDER]*per_frame,o[FPS_PROP_PLACED]*per_frame,
        o[FPS_PROP_TRAFFIC]*per_frame,o[FPS_PROP_DOORS_BARRIERS]*per_frame,
        (o[FPS_PROP_OTHER_SCENERY]+o[FPS_PROP_KOGANE_HOUSE]+o[FPS_PROP_KOGANE_COVER]+o[FPS_PROP_STREET]+grind)*per_frame,o[FPS_PROP_COMBAT]*per_frame);
    runtime_log("FPS_SCENERY kind=%s reason=%s stage=%u serial=%u kogane_house_ms=%.3f kogane_cover_ms=%.3f street_props_ms=%.3f other_ms=%.3f subset_of=other_scenery_ms disjoint=1 house_includes_prefetch=1\n",
        kind,reason,stage,serial,o[FPS_PROP_KOGANE_HOUSE]*per_frame,o[FPS_PROP_KOGANE_COVER]*per_frame,
        o[FPS_PROP_STREET]*per_frame,(o[FPS_PROP_OTHER_SCENERY]+grind)*per_frame);
    if(stage==6)runtime_log("FPS_GRIND kind=%s reason=%s stage=%u serial=%u lights_ms=%.3f lifts_ms=%.3f signs_ms=%.3f remaining_scenery_ms=%.3f subset_of=other_ms disjoint=1 signs_include_prefetch=1\n",
        kind,reason,stage,serial,o[FPS_PROP_GRIND_LIGHTS]*per_frame,o[FPS_PROP_GRIND_LIFTS]*per_frame,
        o[FPS_PROP_GRIND_SIGNS]*per_frame,o[FPS_PROP_OTHER_SCENERY]*per_frame);
    if(stage==6)runtime_log("FPS_GRIND_GEOMETRY kind=%s reason=%s stage=%u serial=%u sign_triangles=%u sign_triangles_per_frame=%.3f frames=%u both_passes=1\n",
        kind,reason,stage,serial,t->grind_sign_triangles,t->frames ? (double)t->grind_sign_triangles/t->frames:0.,t->frames);
    {const unsigned *g=t->geometry_triangles;
     runtime_log("FPS_WORLD_GEOMETRY kind=%s reason=%s stage=%u serial=%u frames=%u sky=%u city_near=%u city_far=%u city_unclassified=%u lift_near=%u lift_far=%u light_strips=%u unit=submitted_triangles both_passes=1 after_clipping=1 city_includes_street_details=1 near_includes_no_lod=1\n",
        kind,reason,stage,serial,t->frames,g[FPS_GEOMETRY_SKY],g[FPS_GEOMETRY_CITY_NEAR],g[FPS_GEOMETRY_CITY_FAR],
        g[FPS_GEOMETRY_CITY_UNCLASSIFIED],g[FPS_GEOMETRY_LIFT_NEAR],g[FPS_GEOMETRY_LIFT_FAR],g[FPS_GEOMETRY_LIGHTS]);}
    {const uint64_t *h=t->render_detail_us+FPS_RENDER_HOUSE_BASE;
     double scale=t->house_profile_frames ? .001/t->house_profile_frames:0.;unsigned reads=0;
     for(unsigned i=FPS_RENDER_HOUSE_BASE;i<FPS_RENDER_DETAILS;i++)reads+=2*t->render_detail_calls[i];
     runtime_log("%s kind=%s reason=%s stage=%u serial=%u sampled_frames=%u period=%u other_ms=%.3f pose_ms=%.3f bounds_ms=%.3f material_ms=%.3f skin_ms=%.3f sort_ms=%.3f clip_submit_ms=%.3f cache_ms=%.3f clock_reads=%u unit=ms_per_sampled_frame disjoint=1\n",
        stage==6 ? "FPS_GRIND_DETAIL":"FPS_HOUSE_DETAIL",kind,reason,stage,serial,t->house_profile_frames,FPS_HOUSE_SAMPLE_PERIOD,h[0]*scale,h[1]*scale,h[2]*scale,h[3]*scale,h[4]*scale,h[5]*scale,h[6]*scale,h[7]*scale,reads);}
    c=t->cpu_us;
    runtime_log("FPS_CPU_CROWD kind=%s reason=%s stage=%u serial=%u city_prepare_ms=%.3f proxies_ms=%.3f occlusion_ms=%.3f pose_prepare_ms=%.3f ped_queue_ms=%.3f npc_draw_ms=%.3f ped_submit_ms=%.3f ped_drawn=%u city_triangles=%u sky_me=%u sky_cpu=%u\n",
        kind,reason,stage,serial,c[FPS_CPU_CITY_PREP]*per_frame,c[FPS_CPU_PED_PROXIES]*per_frame,
        c[FPS_CPU_PED_OCCLUSION]*per_frame,c[FPS_CPU_POSE_PREP]*per_frame,c[FPS_CPU_PED_QUEUE]*per_frame,
        c[FPS_CPU_NPC_DRAW]*per_frame,c[FPS_CPU_PED_SUBMIT]*per_frame,t->ped_drawn,t->city_triangles,t->sky_drawn,t->sky_cpu);
    runtime_fps_render_line(kind,reason,stage,serial,t);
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
#if JGR_GRIND_FOCUS
    runtime_grind_work(reason);
#endif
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
#if JGR_CITY_MOVEMENT_SAMPLES
    runtime_fps_city_samples(reason);
#endif
    StageCityProfile city_timing;stage_city_profile_get(&city_timing);
    runtime_log("FPS_CITY_CALIBRATION reason=%s steps=%u elapsed_us=%u scope=empty_transitions minimum_of=5 exact_overhead_deduction=0\n",
        reason,city_timing.calibration_steps,city_timing.calibration_us);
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
#elif JGR_FPS_SUMMARY
    static unsigned dumped_frames,dumped_title_frames;
    FpsFrameSummary t;fps_profile_summary(FPS_SUMMARY_TITLE_LOGO,&t);
    if(t.frames!=dumped_title_frames) {
        runtime_log("FPS_TITLE_LOGO reason=%s frames=%u elapsed_us=%llu fps=%.3f worst_ms=%.3f over_50ms=%u\n",
            reason,t.frames,(unsigned long long)t.elapsed_us,(double)t.frames*1000000./t.elapsed_us,
            t.worst_us*.001,t.over_50ms);
        dumped_title_frames=t.frames;
    }
    fps_profile_summary(0,&t);
    if(t.frames==dumped_frames)return;
    dumped_frames=t.frames;
    for(unsigned stage=0;stage<FPS_PROFILE_STAGES;stage++) {
        fps_profile_summary(stage,&t);if(!t.frames)continue;
        double elapsed=(double)t.elapsed_us;
        runtime_log("FPS_FRAME_SUMMARY reason=%s stage=%u frames=%u elapsed_us=%llu fps=%.3f frame_ms=%.3f worst_ms=%.3f over_50ms=%u over_100ms=%u cpu_scopes=0 city_samples=0 boundary_intervals_excluded=1\n",
            reason,stage,t.frames,(unsigned long long)t.elapsed_us,
            elapsed>0 ? (double)t.frames*1000000./elapsed:0.,elapsed/(1000.*t.frames),
            t.worst_us*.001,t.over_50ms,t.over_100ms);
    }
    const unsigned zones[]={59,64};
    for(unsigned i=0;i<sizeof zones/sizeof *zones;i++) {
        unsigned on_time=fps_profile_zone_summary(zones[i],&t);
        if(t.frames)runtime_log("FPS_GRIND_ZONE reason=%s stage=6 zone=%u frames=%u fps=%.3f within_34ms=%u worst_ms=%.3f\n",
            reason,zones[i],t.frames,(double)t.frames*1000000./t.elapsed_us,on_time,t.worst_us*.001);
    }
#else
    (void)reason;
#endif
}
