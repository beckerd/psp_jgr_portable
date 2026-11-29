#ifndef JGR_DIAGNOSTICS_H
#define JGR_DIAGNOSTICS_H
/* The game Makefile disables detailed performance instrumentation for normal
   play. SELECT's optional FPS/status overlay and coarse frame clocks remain
   available in every build; they must not be gated by this setting.
   Standalone diagnostic harnesses retain their existing behavior unless
   explicitly testing the diagnostics-off build. */
#ifndef JGR_DIAGNOSTICS
#define JGR_DIAGNOSTICS 1
#endif
#ifndef JGR_VIEW_CAPTURE
#define JGR_VIEW_CAPTURE 0
#endif
#ifndef JGR_RENDER_ISOLATION
#define JGR_RENDER_ISOLATION 0
#endif
#ifndef JGR_CITY_HUNT
#define JGR_CITY_HUNT 0
#endif
#ifndef JGR_CITY_SUBMISSION
#define JGR_CITY_SUBMISSION 0
#endif
#ifndef JGR_CITY_HYPOTHESES
#define JGR_CITY_HYPOTHESES 0
#endif
#ifndef JGR_CITY_TIMING
#define JGR_CITY_TIMING 0
#endif
#ifndef JGR_CITY_MOVEMENT_SAMPLES
#define JGR_CITY_MOVEMENT_SAMPLES 0
#endif
/* Presentation counters only, without CPU scopes, windows or periodic city
   sampling. Keep this separate from the detailed profiling build. */
#ifndef JGR_FPS_SUMMARY
#define JGR_FPS_SUMMARY 0
#endif
#if JGR_FPS_SUMMARY && JGR_FPS_LOGGING
#error "FPS_SUMMARY and detailed FPS_LOGGING are separate capture modes"
#endif
#ifndef JGR_GEOMETRY_PROBE
#define JGR_GEOMETRY_PROBE 0
#endif
#ifndef JGR_GE_SCHEDULE_PROBE
#define JGR_GE_SCHEDULE_PROBE 0
#endif
#ifndef JGR_SAVINGS_PROBE
#define JGR_SAVINGS_PROBE 0
#endif
#ifndef JGR_GRIND_FRAME_COST
#define JGR_GRIND_FRAME_COST 0
#endif
#if JGR_GRIND_FRAME_COST && (!JGR_FPS_LOGGING || !JGR_GRIND_FOCUS || JGR_SAVINGS_PROBE)
#error "Grind frame costs require normal gameplay with FPS and gang scopes"
#endif
#ifndef JGR_GRIND_PROBE
#define JGR_GRIND_PROBE 0
#endif
#if JGR_GRIND_PROBE && !JGR_SAVINGS_PROBE
#error "GRIND_PROBE requires SAVINGS_PROBE"
#endif
#if JGR_SAVINGS_PROBE && (!JGR_FPS_LOGGING || (!JGR_CITY_TIMING && !JGR_GRIND_PROBE) || JGR_DIAGNOSTICS || JGR_VIEW_CAPTURE || JGR_GEOMETRY_PROBE || JGR_GE_SCHEDULE_PROBE)
#error "SAVINGS_PROBE requires FPS, CITY_TIMING unless GRIND_PROBE, and no other diagnostic mode"
#endif
#ifndef JGR_WORKLOAD_PROBE
#define JGR_WORKLOAD_PROBE 0
#endif
#ifndef JGR_CITY_PLAN_PROBE
#define JGR_CITY_PLAN_PROBE 0
#endif
/* The clipping optimization must survive removal of the A/B probe. */
#ifndef JGR_CITY_PLAN
#define JGR_CITY_PLAN JGR_CITY_PLAN_PROBE
#endif
#ifndef JGR_CITY_MESH_REDUCE
#define JGR_CITY_MESH_REDUCE 0
#endif
#ifndef JGR_CITY_MATERIAL_ORDER
#define JGR_CITY_MATERIAL_ORDER 0
#endif
#ifndef JGR_CITY_PALETTE_TRIM
#define JGR_CITY_PALETTE_TRIM 0
#endif
#ifndef JGR_CITY_MATERIAL_PROBE
#define JGR_CITY_MATERIAL_PROBE 0
#endif
#ifndef JGR_WORLD_RES_PROBE
#define JGR_WORLD_RES_PROBE 0
#endif
#ifndef JGR_CITY_CHAIN
#define JGR_CITY_CHAIN 0
#endif
#ifndef JGR_CITY_PARTIAL
#define JGR_CITY_PARTIAL 0
#endif
#ifndef JGR_CITY_PREP_REUSE
#define JGR_CITY_PREP_REUSE 1
#endif
#ifndef JGR_CITY_REPLAY
#define JGR_CITY_REPLAY 1
#endif
#ifndef JGR_CITY_REPLAY_PROBE
#define JGR_CITY_REPLAY_PROBE 0
#endif
#ifndef JGR_CITY_PREP_PROBE
#define JGR_CITY_PREP_PROBE 0
#endif
#ifndef JGR_STATIC_PROPS
#define JGR_STATIC_PROPS 1
#endif
#ifndef JGR_MATERIAL_CLASSIFY
#define JGR_MATERIAL_CLASSIFY 0
#endif
#ifndef JGR_PROP_BOUNDS
#define JGR_PROP_BOUNDS 1
#endif
#ifndef JGR_VEHICLE_NEAR
#define JGR_VEHICLE_NEAR 1
#endif
#ifndef JGR_VEHICLE_NEAR_PROBE
#define JGR_VEHICLE_NEAR_PROBE 0
#endif
#if JGR_VEHICLE_NEAR_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE)
#error "VEHICLE_NEAR_PROBE requires CITY_PARTIAL_PROBE and excludes other prop probes"
#endif
#ifndef JGR_ARROW_EARLY
#define JGR_ARROW_EARLY 1
#endif
#ifndef JGR_ARROW_CENTER
#define JGR_ARROW_CENTER 1
#endif
#ifndef JGR_ARROW_COMPARE_PROBE
#define JGR_ARROW_COMPARE_PROBE 0
#endif
#ifndef JGR_PROP_WORK_PROBE
#define JGR_PROP_WORK_PROBE (JGR_ARROW_COMPARE_PROBE || JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
#endif
#if JGR_ARROW_COMPARE_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || !JGR_ARROW_EARLY || !JGR_ARROW_CENTER)
#error "ARROW_COMPARE_PROBE requires both arrow defaults and CITY_PARTIAL_PROBE, and excludes other comparison probes"
#endif
#ifndef JGR_ARROW_CENTER_PROBE
#define JGR_ARROW_CENTER_PROBE 0
#endif
#if JGR_ARROW_CENTER_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE)
#error "ARROW_CENTER_PROBE requires CITY_PARTIAL_PROBE and excludes other prop/arrow probes"
#endif
#ifndef JGR_ARROW_EARLY_PROBE
#define JGR_ARROW_EARLY_PROBE 0
#endif
#if JGR_ARROW_EARLY_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE)
#error "ARROW_EARLY_PROBE requires CITY_PARTIAL_PROBE and excludes other prop probes"
#endif
#ifndef JGR_PROP_BOUNDS_PROBE
#define JGR_PROP_BOUNDS_PROBE 0
#endif
#if JGR_PROP_BOUNDS_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE)
#error "PROP_BOUNDS_PROBE requires CITY_PARTIAL_PROBE and excludes other prop probes"
#endif
#ifndef JGR_MATERIAL_CLASSIFY_PROBE
#define JGR_MATERIAL_CLASSIFY_PROBE 0
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_STATIC_PROP_PROBE)
#error "MATERIAL_CLASSIFY_PROBE requires CITY_PARTIAL_PROBE and excludes STATIC_PROP_PROBE"
#endif
#ifndef JGR_STATIC_PROP_PROBE
#define JGR_STATIC_PROP_PROBE 0
#endif
#if JGR_STATIC_PROP_PROBE && !JGR_CITY_PARTIAL_PROBE
#error "Static prop comparison requires the partial-plan sweep infrastructure"
#endif
#ifndef JGR_CITY_PARTIAL_PROBE
#define JGR_CITY_PARTIAL_PROBE 0
#endif
#if JGR_CITY_PARTIAL_PROBE && !JGR_CITY_CHAIN_PROBE
#error "CITY_PARTIAL_PROBE uses the city comparison and hotspot capture framework"
#endif
#ifndef JGR_CITY_CHAIN_PROBE
#define JGR_CITY_CHAIN_PROBE 0
#endif
#if JGR_CITY_REPLAY_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_CITY_PREP_PROBE || JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || !JGR_CITY_PREP_REUSE || !JGR_CITY_REPLAY || !JGR_PROP_WORK_PROBE || !JGR_ARROW_EARLY || !JGR_ARROW_CENTER)
#error "CITY_REPLAY_PROBE requires retained city/preparation defaults, both arrow defaults, PROP_WORK_PROBE, and an exclusive CITY_PARTIAL_PROBE comparison"
#endif
#if JGR_CITY_PREP_PROBE && (!JGR_CITY_PARTIAL_PROBE || JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || !JGR_CITY_PREP_REUSE || !JGR_PROP_WORK_PROBE || !JGR_ARROW_EARLY || !JGR_ARROW_CENTER)
#error "CITY_PREP_PROBE requires CITY_PARTIAL_PROBE, CITY_PREP_REUSE, PROP_WORK_PROBE and both arrow defaults, and excludes other comparison probes"
#endif
#if JGR_CITY_CHAIN_PROBE && (!JGR_CITY_PLAN_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_MATERIAL_PROBE)
#error "CITY_CHAIN_PROBE requires CITY_PLAN_PROBE and excludes material/resolution probes"
#endif
#if JGR_WORLD_RES_PROBE && (!JGR_CITY_PLAN_PROBE || JGR_CITY_MATERIAL_PROBE)
#error "WORLD_RES_PROBE requires CITY_PLAN_PROBE and excludes CITY_MATERIAL_PROBE"
#endif
#if JGR_CITY_MATERIAL_PROBE && !JGR_CITY_PLAN_PROBE
#error "CITY_MATERIAL_PROBE requires CITY_PLAN_PROBE"
#endif
#if JGR_CITY_PLAN_PROBE && !JGR_WORKLOAD_PROBE
#error "CITY_PLAN_PROBE requires WORKLOAD_PROBE"
#endif
#if JGR_WORKLOAD_PROBE && !JGR_GE_SCHEDULE_PROBE
#error "WORKLOAD_PROBE requires GE_SCHEDULE_PROBE"
#endif
#if JGR_GE_SCHEDULE_PROBE && (!JGR_FPS_LOGGING || !JGR_CITY_TIMING || JGR_GEOMETRY_PROBE || JGR_VIEW_CAPTURE || JGR_DIAGNOSTICS)
#error "GE_SCHEDULE_PROBE needs FPS/CITY_TIMING and excludes other diagnostic modes"
#endif
#if JGR_GEOMETRY_PROBE && (!JGR_CITY_TIMING || !JGR_FPS_LOGGING || JGR_VIEW_CAPTURE)
#error "GEOMETRY_PROBE requires CITY_TIMING/FPS_LOGGING and excludes VIEW_CAPTURE"
#endif
#ifndef JGR_GPU_FOCUS
#define JGR_GPU_FOCUS 0
#endif
#ifndef JGR_RIVAL_TEST
#define JGR_RIVAL_TEST 0
#endif
#ifndef JGR_TRAFFIC_TEST
#define JGR_TRAFFIC_TEST 0
#endif
#if JGR_TRAFFIC_TEST && (!JGR_RENDER_ISOLATION || JGR_CITY_SUBMISSION || JGR_CITY_HUNT || JGR_RIVAL_TEST || JGR_GPU_FOCUS || JGR_CITY_HYPOTHESES)
#error "TRAFFIC_TEST requires RENDER_ISOLATION and excludes other target tests"
#endif
#if JGR_RIVAL_TEST && (!JGR_CITY_SUBMISSION || JGR_GPU_FOCUS || JGR_CITY_HYPOTHESES)
#error "RIVAL_TEST requires CITY_SUBMISSION and excludes other target tests"
#endif
#ifndef JGR_GPU_REPLAY
#define JGR_GPU_REPLAY 0
#endif
#if JGR_GPU_REPLAY && (!JGR_DIAGNOSTICS || !JGR_VIEW_CAPTURE || JGR_RENDER_ISOLATION)
#error "GPU_REPLAY requires DIAGNOSTICS/VIEW_CAPTURE and excludes RENDER_ISOLATION"
#endif
#if JGR_GPU_FOCUS && (!JGR_CITY_SUBMISSION || JGR_CITY_HYPOTHESES)
#error "GPU_FOCUS requires CITY_SUBMISSION and excludes CITY_HYPOTHESES"
#endif
#if JGR_CITY_HYPOTHESES && !JGR_CITY_SUBMISSION
#error "CITY_HYPOTHESES requires CITY_SUBMISSION"
#endif
#if JGR_CITY_SUBMISSION && (!JGR_RENDER_ISOLATION || JGR_CITY_HUNT)
#error "CITY_SUBMISSION requires RENDER_ISOLATION and excludes CITY_HUNT"
#endif
#if JGR_CITY_HUNT && !JGR_RENDER_ISOLATION
#error "CITY_HUNT requires RENDER_ISOLATION"
#endif
#if JGR_RENDER_ISOLATION && !JGR_VIEW_CAPTURE
#error "RENDER_ISOLATION requires VIEW_CAPTURE"
#endif
#if JGR_VIEW_CAPTURE && (!JGR_DIAGNOSTICS || !JGR_FPS_LOGGING)
#error "VIEW_CAPTURE requires DIAGNOSTICS=1 and FPS_LOGGING=1"
#endif
/* Release packages do not probe development fixture files on Memory Stick.
   Isolated regression builds may explicitly enable them without enabling
   per-frame performance instrumentation. The SELECT overlay is independent. */
#ifndef JGR_TEST_FIXTURES
#define JGR_TEST_FIXTURES (JGR_DIAGNOSTICS || !JGR_PORTABLE_ASSETS)
#endif
#if JGR_DIAGNOSTICS
#define JGR_PROFILE_CLOCK() sceKernelGetSystemTimeLow()
#else
#define JGR_PROFILE_CLOCK() 0u
#endif
#endif
