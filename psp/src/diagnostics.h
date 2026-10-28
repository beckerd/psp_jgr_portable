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
#ifndef JGR_GEOMETRY_PROBE
#define JGR_GEOMETRY_PROBE 0
#endif
#ifndef JGR_GE_SCHEDULE_PROBE
#define JGR_GE_SCHEDULE_PROBE 0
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
