#ifndef JGR_FPS_PROFILE_H
#define JGR_FPS_PROFILE_H
#include <stdint.h>
#include "diagnostics.h"
#include "gfx.h"
#include "city_profile.h"
/* Bounded presentation/FPS capture with player and effects categories.
   JGR_CITY_TIMING adds exclusive city scopes. Fixture probes and periodic
   disk writes remain disabled. */
#ifndef JGR_FPS_LOGGING
#define JGR_FPS_LOGGING 0
#endif
#if JGR_DIAGNOSTICS || JGR_FPS_LOGGING
#define JGR_WAIT_CLOCK() sceKernelGetSystemTimeLow()
#else
#define JGR_WAIT_CLOCK() 0u
#endif
#define FPS_PROFILE_WINDOWS 16u
#define FPS_PROFILE_STAGES 7u
#define FPS_PROFILE_SLOW_WINDOWS 4u
#define FPS_PROFILE_BYTES (JGR_FPS_LOGGING ? 32768u:0u)
enum { FPS_CPU_LOGIC=0,FPS_CPU_DRAW=LOGIC_SECTIONS,
       FPS_CPU_CITY_PREP=FPS_CPU_DRAW+GFX_SECTIONS,FPS_CPU_PED_PROXIES,
       FPS_CPU_PED_OCCLUSION,FPS_CPU_POSE_PREP,FPS_CPU_PED_QUEUE,
       FPS_CPU_NPC_DRAW,FPS_CPU_PED_SUBMIT,FPS_CPU_PHASES };
/* Exclusive children of LOGIC_PLAYER, not additional CPU work. Remainder
   includes player simulation/input and any work without a child scope. */
enum { FPS_PLAYER_REMAINDER,FPS_PLAYER_NPC_WAIT,FPS_PLAYER_WORLD,
       FPS_PLAYER_TRAFFIC,FPS_PLAYER_PROP_CONTACTS,FPS_PLAYER_VEHICLE_CONTACTS,
       FPS_PLAYER_CAMERA,FPS_PLAYER_AUDIO,FPS_PLAYER_PHASES };
/* Nested details preserve the original player buckets. The first six are
   exclusive children of remainder; the last three subdivide camera. */
enum { FPS_DETAIL_ANIMATION,FPS_DETAIL_BODY,FPS_DETAIL_GROUND,
       FPS_DETAIL_EFFECTS,FPS_DETAIL_WATER,FPS_DETAIL_SOUND,
       FPS_DETAIL_CAMERA_BODY,FPS_DETAIL_CAMERA_EYE,FPS_DETAIL_CAMERA_GROUND,
       FPS_PLAYER_DETAILS };
/* Effect groups are exclusive children of GFX_EFFECTS. City details come
   from the existing exclusive CityProfiler, latched after both city spans. */
enum { FPS_RENDER_PICKUPS,FPS_RENDER_PLAYER_FX,FPS_RENDER_RIVAL_MIST,
       FPS_RENDER_BUBBLE,FPS_RENDER_WORLD_ARROWS,FPS_RENDER_ATTACHED_ARROWS,
       FPS_RENDER_ATTACHED_PAINT,FPS_RENDER_CITY_BASE,
       FPS_RENDER_HOUSE_BASE=FPS_RENDER_CITY_BASE+CITY_PHASE_COUNT,
       FPS_RENDER_HOUSE_OTHER=FPS_RENDER_HOUSE_BASE,FPS_RENDER_HOUSE_POSE,FPS_RENDER_HOUSE_BOUNDS,
       FPS_RENDER_HOUSE_MATERIAL,FPS_RENDER_HOUSE_SKIN,FPS_RENDER_HOUSE_SORT,FPS_RENDER_HOUSE_CLIP,
       FPS_RENDER_HOUSE_CACHE,FPS_RENDER_DETAILS };
#define FPS_HOUSE_SAMPLE_PERIOD 8u
/* Emitted triangles, after clipping, in both material passes. City near
   includes geometry with no alternate LOD. These families are disjoint;
   the historical city_triangles field may also include later shared props. */
enum { FPS_GEOMETRY_SKY,FPS_GEOMETRY_CITY_NEAR,FPS_GEOMETRY_CITY_FAR,
       FPS_GEOMETRY_CITY_UNCLASSIFIED,FPS_GEOMETRY_LIFT_NEAR,
       FPS_GEOMETRY_LIFT_FAR,FPS_GEOMETRY_LIGHTS,FPS_GEOMETRY_GROUPS };
enum { FPS_CITY_DRAWS,FPS_CITY_TEXTURES,FPS_CITY_FAST_TRIANGLES,FPS_CITY_TESTED_TRIANGLES,
       FPS_CITY_CLIPPED_VERTICES,FPS_CITY_CLASSIFIED_VERTICES,FPS_CITY_CACHED_CALLS,
       FPS_CITY_JOINED_DRAWS,FPS_CITY_BASE_WORK,FPS_CITY_PLAN_QUERIES=FPS_CITY_BASE_WORK,FPS_CITY_PLAN_HITS,FPS_CITY_PLAN_BUILDS,
       FPS_CITY_PLAN_VERTICES,FPS_CITY_PLAN_INDICES,FPS_CITY_PLAN_FAILURES,FPS_CITY_WORK };
/* Exclusive children of GFX_PROPS. Preserve its historical total, which
   includes vehicle rendering and combat visuals as well as scenery. */
enum { FPS_PROP_REMAINDER,FPS_PROP_PLACED,FPS_PROP_TRAFFIC,
       FPS_PROP_DOORS_BARRIERS,FPS_PROP_OTHER_SCENERY,FPS_PROP_COMBAT,
       FPS_PROP_KOGANE_HOUSE,FPS_PROP_KOGANE_COVER,FPS_PROP_STREET,
       FPS_PROP_GRIND_LIGHTS,FPS_PROP_GRIND_LIFTS,FPS_PROP_GRIND_SIGNS,
       FPS_PROP_PHASES };
typedef struct {unsigned previous,epoch;} FpsPlayerScope;
typedef struct {unsigned frame;int zone;float position[3],eye[3],forward_x,forward_z;} FpsProfileScene;
typedef struct {
    uint64_t elapsed_us,ge_us,vblank_us,ped_wait_us,render_wait_us;
    uint64_t cpu_us[FPS_CPU_PHASES];
    uint64_t player_us[FPS_PLAYER_PHASES];
    uint64_t player_detail_us[FPS_PLAYER_DETAILS];
    unsigned player_detail_calls[FPS_PLAYER_DETAILS];
    uint64_t render_detail_us[FPS_RENDER_DETAILS],city_work[FPS_CITY_WORK];
    unsigned render_detail_calls[FPS_RENDER_DETAILS];
    unsigned house_profile_frames;
    uint64_t city_span_us[2],city_clock_reads;
    unsigned city_profile_frames,city_profile_errors;
    uint64_t prop_us[FPS_PROP_PHASES];
    unsigned player_ticks,player_tick_frames,player_zero_tick_frames,player_multi_tick_frames,player_max_ticks;
    unsigned frames,worst_us,over_50ms,over_100ms,ped_jobs,ped_fallbacks;
    unsigned sky_drawn,sky_cpu,ped_drawn,city_triangles,grind_sign_triangles;
    unsigned geometry_triangles[FPS_GEOMETRY_GROUPS];
    uint64_t traffic_wait_us;
    unsigned traffic_jobs,traffic_fallbacks,traffic_detail_fallbacks,traffic_late,traffic_prefetched,traffic_invalidated;
} FpsProfileTotal;
typedef struct {FpsProfileTotal total;unsigned serial,stage;FpsProfileScene worst_scene;} FpsProfileWindow;
#define FPS_CITY_SAMPLE_PERIOD 61u
#define FPS_CITY_SAMPLE_RECENT 16u
#define FPS_CITY_SAMPLE_SLOW 4u
#define FPS_CITY_SAMPLE_BYTES ((JGR_FPS_LOGGING && JGR_CITY_MOVEMENT_SAMPLES) ? 6144u:0u)
typedef struct {
    unsigned serial,stage;
    FpsProfileScene scene;
    unsigned elapsed_us,cpu_us,player_us,prepare_us,draw_us,ge_us,vblank_us,clock_reads;
    unsigned phase_us[CITY_PHASE_COUNT],phase_calls[CITY_PHASE_COUNT],work[FPS_CITY_WORK];
    unsigned clip[16]; /* exact float bits, for replaying the sampled view */
} FpsCitySample;
#if JGR_FPS_LOGGING && JGR_CITY_MOVEMENT_SAMPLES
/* Called once before the two city spans. Only eligible gameplay advances
   the cadence. No clocks, formatting or allocation in this collector. */
int fps_profile_city_sample_begin(int eligible,const float clip[16]);
unsigned fps_profile_city_sample_count(void);
int fps_profile_city_sample(unsigned serial,FpsCitySample *out);
int fps_profile_city_sample_slow(unsigned index,FpsCitySample *out);
#else
static inline int fps_profile_city_sample_begin(int eligible,const float clip[16]){(void)eligible;(void)clip;return 0;}
static inline unsigned fps_profile_city_sample_count(void){return 0;}
static inline int fps_profile_city_sample(unsigned serial,FpsCitySample *out){(void)serial;(void)out;return 0;}
static inline int fps_profile_city_sample_slow(unsigned index,FpsCitySample *out){(void)index;(void)out;return 0;}
#endif
#if JGR_FPS_LOGGING
#define FPS_PHASE(section) fps_profile_phase((section),sceKernelGetSystemTimeLow())
#define FPS_PROP_PHASE(section) fps_profile_prop_phase((section),sceKernelGetSystemTimeLow())
/* Disjoint, coarse main-thread wall times, including thread preemption and
   ME joins inside a phase. Display waits are outside these phases. CPU work
   and scene belong to the submitted frame; its presentation interval may
   also overlap the following frame's logic. Never add wait subsets twice. */
void fps_profile_frame_begin(uint32_t now);
void fps_profile_phase(unsigned phase,uint32_t now);
void fps_profile_stop(uint32_t now);
/* Sequential draw groups only; ignored outside GFX_PROPS and reset to
   remainder on each parent phase entry. Includes both material passes. */
void fps_profile_prop_phase(unsigned phase,uint32_t now);
int fps_profile_player_active(void);
FpsPlayerScope fps_profile_player_enter(unsigned phase,uint32_t now);
void fps_profile_player_leave(const FpsPlayerScope *,uint32_t now);
/* Detail clocks are active only inside their original player parent. Nested
   details exclude each other; a world/audio child suspends remainder detail. */
int fps_profile_player_detail_active(unsigned detail);
FpsPlayerScope fps_profile_player_detail_enter(unsigned detail,uint32_t now);
void fps_profile_player_detail_leave(const FpsPlayerScope *,uint32_t now);
int fps_profile_render_detail_active(unsigned detail);
FpsPlayerScope fps_profile_render_detail_enter(unsigned detail,uint32_t now);
void fps_profile_render_detail_leave(const FpsPlayerScope *,uint32_t now);
/* At most once per submitted frame, after both city spans close. The
   counters and times exclude props sharing the same Stage allocation. */
void fps_profile_city_detail(const CityTiming *,const unsigned work[FPS_CITY_WORK]);
/* Completed actor ticks within LOGIC_PLAYER only. Main excludes counter
   resets; tick_frames is the denominator, not all gameplay frames. */
void fps_profile_player_ticks(unsigned ticks);
void fps_profile_scene(const FpsProfileScene *,unsigned pedestrians,unsigned city_triangles,unsigned sky_drawn,unsigned sky_cpu);
void fps_profile_grind_triangles(unsigned submitted);
void fps_profile_geometry(unsigned group,unsigned submitted);
/* Main thread only. Context is latched with its submitted display list,
   never inferred from the next frame's gameplay/menu state. */
void fps_profile_gameplay(unsigned stage,int active);
void fps_profile_work(unsigned wait_us,unsigned render_wait_us,unsigned jobs,unsigned fallbacks);
/* Handoff polling/cache cost is a subset of traffic/player wall time.
   Jobs are consumed ME results; prefetched is a subset. Late/invalidated
   counts expose missed preparation rather than hiding work in CPU fallback. */
void fps_profile_traffic(unsigned wait,unsigned jobs,unsigned fallbacks,unsigned details,unsigned late,unsigned prefetched,unsigned invalidated);
void fps_profile_submit(void);
void fps_profile_present(uint32_t now,unsigned ge_us,unsigned vblank_us);
/* Exclude loading, pause/log I/O and suspend intervals, including a pending
   presentation. Retain the partial sample and all cumulative totals. */
void fps_profile_break(void);
void fps_profile_total(unsigned stage,FpsProfileTotal *out); /* 0 = all gameplay */
/* Submitted CPU work, before its future display wait. No counter reset. */
int fps_profile_pending(FpsProfileTotal *out);
unsigned fps_profile_window_count(void);
int fps_profile_window(unsigned serial,FpsProfileWindow *out);
int fps_profile_slow_window(unsigned index,FpsProfileWindow *out);
#else
#define FPS_PHASE(section) ((void)0)
#define FPS_PROP_PHASE(section) ((void)0)
#if JGR_FPS_SUMMARY
typedef struct {
    uint64_t elapsed_us;
    unsigned frames,worst_us,over_50ms,over_100ms;
} FpsFrameSummary;
/* Keep title presentations separate from the per-city gameplay totals. */
#define FPS_SUMMARY_TITLE_LOGO FPS_PROFILE_STAGES
void fps_profile_frame_begin(uint32_t now);
void fps_profile_gameplay(unsigned stage,int active);
void fps_profile_title_logo(void);
void fps_profile_submit(void);
void fps_profile_present(uint32_t now,unsigned ge,unsigned vblank);
void fps_profile_break(void);
void fps_profile_summary(unsigned stage,FpsFrameSummary *out);
void fps_profile_grind_zone(int zone);
unsigned fps_profile_zone_summary(unsigned zone,FpsFrameSummary *out);
#else
static inline void fps_profile_frame_begin(uint32_t n){(void)n;}
static inline void fps_profile_gameplay(unsigned s,int a){(void)s;(void)a;}
static inline void fps_profile_submit(void){}
static inline void fps_profile_present(uint32_t n,unsigned g,unsigned v){(void)n;(void)g;(void)v;}
static inline void fps_profile_break(void){}
#endif
static inline void fps_profile_work(unsigned w,unsigned r,unsigned j,unsigned f){(void)w;(void)r;(void)j;(void)f;}
static inline void fps_profile_traffic(unsigned w,unsigned j,unsigned f,unsigned d,unsigned l,unsigned p,unsigned i){(void)w;(void)j;(void)f;(void)d;(void)l;(void)p;(void)i;}
#endif
#endif
