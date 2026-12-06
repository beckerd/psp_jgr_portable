#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspge.h>
#include <stdint.h>
#include <string.h>
#include "gfx.h"
#include "gameplay_clock.h"
#include "garage_render_list.h"
#include "gfx_buffer.h"
#include "diagnostics.h"
#include "geometry_probe.h"
#include "ge_schedule_probe.h"
#include "savings_probe.h"
#include "view_probe.h"
#include "grind_work.h"
#include "grind_frame_cost.h"
#include "grind_tour.h"
#include "hang.h"
#include "fps_counter.h" /* 30-Hz presentation pacing; HUD is opt-in in main. */
#include "fps_profile.h"
#include "shadow_cost.h"
#include "level_shadow_draw.h"
#include "charanim.h"
#include "ge_submit.h"
#include "ge_writeback.h"
#include "ge_projection.h"
#include "stage.h"
#include "object_graffiti.h"
#include "set_object_render.h"
#include "pedestrian_memory.h"
#include "sky_me.h"
#include "traffic_me.h"
#include "actor_render_job.h"
#include "gfx_probe.inc"

#define BUF_WIDTH GFX_BUFFER_WIDTH
/* 16-bit colour buffers halve the GE's framebuffer traffic and leave 557 KB
   more VRAM for pinned stage textures; measured on hardware this returns about
   1.5 ms per frame across logic and submission because the CPU's memory
   stalls shrink when the GE reads less. Dithering hides most of the banding.
   Build with -DJGR_COLOR_16BIT=0 for the original 8888 buffers. */
#define GFX_COLOR_PSM (JGR_COLOR_16BIT ? GU_PSM_5650:GU_PSM_8888)

/* sceGuGetMemory() also carves transient CPU-skinned character vertices out
 * of this arena.  The exact vehicle/prop banks add enough draw calls to push
 * the old 512 KiB list a few KiB past its end in crowded Shibuya views,
 * corrupting the globals immediately after it. Source final-stage cel
 * splitting now uses up to 856,192 bytes of transient arena/actor vertices
 * alone (whole-scene sanitizer fixture); player, effects and GE commands
 * need their own headroom. Keep a two-MiB list within the 32-MiB target. */
/* The packet cache replaces repeated transient vertices. Its 240 KiB comes
 * from this arena, preserving the 32 MiB memory budget. The remaining
 * arena also lends 57 KiB to cached CPU skin/pose/light workspace. Published
 * vertices keep their own live-list storage. Static city commands borrow a
 * further 516 KiB (including city batch bounds) plus 144 KiB for visibility data.
 * Native pedestrian sidecar/owner-cache scratch borrow another 56 KiB;
 * current city masks, visible list and pedestrian cones borrow 10 KiB. The
 * combined budget stays fixed; WORLD_LIST_BYTES is the remaining capacity. */
/* Charge both the shared Final preparation workspace and its bounded,
   bank-owned index maps here so total renderer memory stays fixed. */
/* charanim.c keeps two more bytes for each page of its packet pool: the frame
   in which a draw last held the page. Charged to this arena like the pool. */
#define CHAR_GE_PACKET_USED_BYTES (CHAR_GE_PACKET_BYTES/256u*2u)
#define WORLD_LIST_BYTES (2u*1024u*1024u-CHAR_GE_PACKET_BYTES-CHAR_GE_PACKET_EXTRA_BYTES-CHAR_GE_PACKET_USED_BYTES-CHAR_GE_GROUP_METADATA_BYTES-CHAR_CPU_WORK_BYTES-CHAR_DRAW_PLAN_BYTES-CHAR_PREPARATION_BYTES-CHAR_TRAFFIC_LOCAL_BYTES-CHAR_MATERIAL_CACHE_BYTES-CHAR_ARROW_BYTES-CHAR_LOD_BYTES-CHAR_PED_SHARED_BYTES-CHAR_FINAL_INDEXED_WORK_BYTES-CHAR_FINAL_INDEXED_MAP_BYTES-CHAR_FINAL_CLIP_BYTES-CHAR_FINAL_CEL_PACKET_BYTES-STAGE_COMMAND_BYTES-STAGE_CHAIN_BYTES-STAGE_CITY_PLAN_BYTES-STAGE_MATERIAL_ORDER_BYTES-STAGE_PALETTE_BYTES-STAGE_VISIBILITY_BYTES-STAGE_PREPARED_BYTES-STAGE_PREP_WORK_BYTES-STAGE_FRUSTUM_BYTES-STAGE_PED_PROXY_BYTES-PED_ME_WORK_BYTES-FPS_PROFILE_BYTES-SHADOW_COST_BYTES-SHADOW_ACTOR_BATCH_BYTES-SKY_ME_WORK_BYTES-TRAFFIC_ME_WORK_BYTES-SET_OBJECT_WORK_BYTES-ACTOR_ME_WORK_BYTES-GFO_DRAW_WORK_BYTES-(JGR_RENDER_ISOLATION ? ISO_BUDGET_BYTES:0u)-(JGR_GPU_REPLAY ? GPU_REPLAY_BYTES:0u)-GEOMETRY_PROBE_BYTES-GE_SCHEDULE_PROBE_BYTES-SAVINGS_PROBE_BYTES-GRIND_WORK_BYTES-GRIND_FRAME_COST_BYTES-GRIND_TOUR_BYTES-VIEW_PROBE_BYTES)
/* City command packets occupy the tail during gameplay. The garage has
   no city draws, so it can reuse that tail for its larger resident list.
   This replaces stage.c's separate static array: total RAM is unchanged. */
static unsigned int __attribute__((aligned(64))) dlist[(WORLD_LIST_BYTES+STAGE_COMMAND_BYTES)/4];
static unsigned list_capacity=WORLD_LIST_BYTES;
int gfx_room_list_active;
void *gfx_stage_command_memory(void){return (unsigned char *)dlist+WORLD_LIST_BYTES;}
unsigned gfx_list_available(void)
{
    unsigned used=sceGuCheckList();
    return used<list_capacity ? list_capacity-used:0;
}
static unsigned present_vblank;
#if JGR_VIEW_DIAGNOSTIC
static unsigned view_last_swap, view_next_logic_start;
static int view_swap_valid, view_logic_valid;
#endif
#if JGR_RUNTIME_REPORTS
static FpsPlayerPosition motion_scene,motion_pending,motion_presented;
static FpsMissionPacing motion_pacing;
static unsigned motion_presentations,motion_sample_start,motion_submit_us;
static int motion_sample_armed;
static struct {unsigned valid,cpu_us,world,receivers,retained_vertices;} sampled_shadows;
int fps_sampling_shibuya(void)
{return motion_sample_armed && motion_scene.mission==FPS_MOTION_SHIBUYA_FIRST;}
void fps_record_shadow_submission(unsigned cpu_us,unsigned world,unsigned receivers,unsigned retained_vertices)
{
    sampled_shadows.valid=1;sampled_shadows.cpu_us=cpu_us;
    sampled_shadows.world=world;sampled_shadows.receivers=receivers;
    sampled_shadows.retained_vertices=retained_vertices;
}
void fps_observe_player(FpsMotionMission mission,float x,float y,float z)
{motion_scene=(FpsPlayerPosition){x,y,z,mission};}
void fps_take_motion_pacing(FpsMissionPacing counts)
{
    memcpy(counts,motion_pacing,sizeof motion_pacing);
    memset(motion_pacing,0,sizeof motion_pacing);
    motion_scene.mission=motion_pending.mission=motion_presented.mission=0;
    motion_sample_armed=0;sampled_shadows.valid=0;
}
#endif
static void *draw_buffer;
unsigned gfx_draw_buffer_offset(void){return (unsigned)(uintptr_t)draw_buffer;}
static unsigned title_target;
static int present_started;
float gfx_gameplay_elapsed(GameplayClock *clock, int live, float wall_dt)
{
    return gameplay_clock_step(clock,present_vblank,live && present_started,wall_dt);
}
static int pending_present,pending_vsync;
static int begin_prepared;
#if JGR_GE_SCHEDULE_PROBE
static int schedule_player_open;
#endif
#if JGR_DIAGNOSTICS
static GfxProfile profile;
static unsigned frame_start,render_start;
static unsigned section_start;
static int section_current;
static unsigned logic_start;
static unsigned pending_frame_start,last_present,frame_logic_us;
static int logic_current;
static int capture_enabled;
static unsigned capture_serial;
static GfxFrameSample capture_current,capture_pending,capture_completed;
#endif
#include "gfx_replay.inc"
void gfx_capture_mode(int enabled)
{
#if JGR_DIAGNOSTICS
    capture_enabled=!!enabled;capture_current=(GfxFrameSample){0};capture_pending=(GfxFrameSample){0};capture_completed=(GfxFrameSample){0};
#else
    (void)enabled;
#endif
}
int gfx_capture_latest(GfxFrameSample *out)
{
#if JGR_DIAGNOSTICS
    if(!capture_enabled || !capture_completed.serial)return 0;*out=capture_completed;return 1;
#else
    (void)out;return 0;
#endif
}
int gfx_capture_submitted(GfxFrameSample *out)
{
#if JGR_DIAGNOSTICS
    if(!capture_enabled || !capture_pending.serial)return 0;*out=capture_pending;return 1;
#else
    (void)out;return 0;
#endif
}
void gfx_frame_start(unsigned now)
{
#if JGR_VIEW_DIAGNOSTIC
    view_next_logic_start=now;
    view_logic_valid=1;
#endif
    begin_prepared=0;
#if JGR_RUNTIME_REPORTS
    motion_scene.mission=0;
#endif
#if JGR_GE_SCHEDULE_PROBE
    schedule_player_open=0;ge_schedule_logic_begin();
#endif
    fps_profile_frame_begin(now);
#if JGR_DIAGNOSTICS
    frame_start=logic_start=now;logic_current=LOGIC_OTHER;
    if(capture_enabled){capture_current=(GfxFrameSample){0};capture_current.serial=++capture_serial;}
#else
    (void)now;
#endif
}
void gfx_note_resume(unsigned now)
{
#if JGR_VIEW_DIAGNOSTIC
    view_probe_cancel();
    view_swap_valid=view_logic_valid=0;
#endif
    fps_profile_break();
    /* GE/EDRAM restoration belongs to the OS. Retain any pending list and
       its resource pins, but do not count sleep as a slow rendered frame
       or wait against a VBlank count from before suspend. */
    present_started=0;begin_prepared=0;
#if JGR_RUNTIME_REPORTS
    motion_scene.mission=motion_pending.mission=motion_presented.mission=0;
#endif
#if JGR_DIAGNOSTICS
    last_present=0;pending_frame_start=now;
    frame_start=logic_start=0;profile=(GfxProfile){0};
    capture_current=(GfxFrameSample){0};capture_pending=(GfxFrameSample){0};capture_completed=(GfxFrameSample){0};
#else
    (void)now;
#endif
}
void gfx_profile_logic(int section)
{
    hang_mark(HANG_LOGIC+(unsigned)section);
#if JGR_GE_SCHEDULE_PROBE
    if(ge_schedule_running()) {
        if(schedule_player_open && section!=LOGIC_PLAYER) {
            ge_schedule_player_gpu(1,sceGeDrawSync(1));schedule_player_open=0;
        }
        if(!schedule_player_open && section==LOGIC_PLAYER) {
            ge_schedule_player_gpu(0,sceGeDrawSync(1));schedule_player_open=1;
        }
    }
#endif
#if JGR_FPS_LOGGING
    FPS_PHASE(FPS_CPU_LOGIC+(unsigned)section);
#endif
#if JGR_DIAGNOSTICS
    if(!logic_start)return;
    unsigned now=sceKernelGetSystemTimeLow();
    profile.logic_section_us[logic_current]+=now-logic_start;
    if(capture_enabled)capture_current.logic_section_us[logic_current]+=now-logic_start;
    logic_start=now;logic_current=section;
#endif
}
void gfx_profile_section(int section)
{
    gfx_replay_scope(section,0);
    probe_section(section);
    hang_mark(HANG_DRAW+(unsigned)section);
#if JGR_FPS_LOGGING
    FPS_PHASE(FPS_CPU_DRAW+(unsigned)section);
#endif
#if JGR_DIAGNOSTICS
    unsigned now=sceKernelGetSystemTimeLow();
    profile.section_us[section_current]+=now-section_start;
    if(capture_enabled)capture_current.section_us[section_current]+=now-section_start;
    section_start=now;section_current=section;
#endif
}
int gfx_profile_read(GfxProfile *out)
{
#if JGR_DIAGNOSTICS
    if(profile.frames<60)return 0;
    *out=profile;profile=(GfxProfile){0};return 1;
#else
    (void)out;return 0;
#endif
}
void gfx_profile_totals(GfxProfile *out)
{
#if JGR_DIAGNOSTICS
    *out=profile;
#else
    *out=(GfxProfile){0};
#endif
}

void gfx_init(void)
{
    /* The loader zero-fills BSS (where dlist lives) through the cached path,
     * but pspgu writes GE commands through the uncached alias. Flush those
     * dirty lines once, or they can evict later and corrupt the live display
     * list — hangs the GE on real hardware (invisible in PPSSPP). */
    sceKernelDcacheWritebackInvalidateAll();

    sceGuInit();
#if JGR_RENDER_ISOLATION || JGR_GPU_REPLAY
    sceGuSetCallback(GU_CALLBACK_FINISH,probe_finish_callback);
#endif
#if JGR_GPU_REPLAY
    gfx_raster_probe(1,0);
#endif
    /* Swap only inside our scheduled VBlank; do not defer another blank. */
    guSwapBuffersBehaviour(PSP_DISPLAY_SETBUF_NEXTHSYNC);
    sceGuStart(GU_DIRECT, dlist);
    sceGuDrawBuffer(GFX_COLOR_PSM, (void *)0, BUF_WIDTH);
    sceGuDispBuffer(SCR_W, SCR_H, (void *)(uintptr_t)GFX_DISPLAY_OFFSET, BUF_WIDTH);
    sceGuDepthBuffer((void *)(uintptr_t)(2u*BUF_WIDTH*SCR_H*GFX_COLOR_BYTES), BUF_WIDTH);
    if(JGR_COLOR_16BIT)sceGuEnable(GU_DITHER);
    sceGuOffset(2048 - SCR_W / 2, 2048 - SCR_H / 2);
    sceGuViewport(2048, 2048, SCR_W, SCR_H);
    sceGuDepthRange(GE_DEPTH_NEAR, GE_DEPTH_FAR);   /* Full 16-bit reversed depth precision. */
    sceGuScissor(0, 0, SCR_W, SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_FALSE);          /* GU_FALSE = depth writes ON */
    sceGuShadeModel(GU_SMOOTH);
    sceGuFrontFace(GU_CW);
    sceGuEnable(GU_CULL_FACE);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuDisable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

/* The two colour buffers and the 16-bit depth buffer end at 0x154000 with
   8888 colour and at 0xcc000 with 5650. Keep the title's temporary target out
   of the stage texture allocator. Texture pins live until stage_free; never
   evict them during a draw. */
void *gfx_stage_texture_memory(unsigned *bytes)
{
    const unsigned first=BUF_WIDTH*SCR_H*(2u*GFX_COLOR_BYTES+2u);
    unsigned size=title_target ? title_target:sceGeEdramGetSize();*bytes=size>first ? size-first:0;
    if(!*bytes)return NULL;
    gfx_wait_idle();
    return (void *)(((uintptr_t)sceGeEdramGetAddr()|0x40000000u)+first);
}

void gfx_term(void)
{
    gfx_wait_idle();
    sceGuTerm();
}

/* Finish the previous frame only when its resources must be reused. The
   single list arena and all GE packet pins remain live during game logic. */
void gfx_wait_idle(void)
{
    if(!pending_present)return;
    unsigned phase=hang_mark(HANG_GE_WAIT);
#if JGR_RUNTIME_REPORTS
    int measure_motion=motion_sample_armed && motion_pending.mission;
#else
    int measure_motion=0;
#endif
#if JGR_VIEW_DIAGNOSTIC
    unsigned view_refreshes=0;
#endif
    int time_fence=measure_motion || JGR_DIAGNOSTICS || JGR_FPS_LOGGING || JGR_VIEW_DIAGNOSTIC;
    unsigned waiting=time_fence ? sceKernelGetSystemTimeLow():0;
    sceGuSync(0,0);
    unsigned done=time_fence ? sceKernelGetSystemTimeLow():0;
#if JGR_GPU_REPLAY
    if(replay.recording) {
        GfxFrameSample normal=capture_pending;probe_complete(&normal,waiting);
        replay_after_fence(&normal,done-waiting);
        fps_profile_break(); /* do not queue the diagnostic pause as gameplay FPS */
    }
#endif
    chars_frame_end();
#if JGR_GRIND_FRAME_COST
    unsigned resources_done=sceKernelGetSystemTimeLow(),display_us=0,refreshes=0;
#endif
    if(pending_vsync) {
        hang_mark(HANG_VBLANK);
        /* If rendering finishes inside the due VBlank, it is already safe
           to present. Waiting for its next leading edge costs a refresh. */
        sceDisplayWaitVblank();
        unsigned now=sceDisplayGetVcount();
        while(!frame_pacer_due(present_vblank,now,present_started)) {
            sceDisplayWaitVblankStart();now=sceDisplayGetVcount();
        }
#if JGR_GRIND_FRAME_COST
        display_us=sceKernelGetSystemTimeLow()-resources_done;
        if(present_started)refreshes=now-present_vblank;
#endif
#if JGR_RUNTIME_REPORTS
        if(motion_pending.mission) {
            FpsMotionPacing *p=present_started ?
                fps_motion_interval(motion_pacing,motion_presented,motion_pending,now-present_vblank):NULL;
            if(p && measure_motion) {
                p->samples++;p->submit_us+=motion_submit_us;p->before_fence_us+=(unsigned)(waiting-motion_sample_start);
                p->fence_wait_us+=(unsigned)(done-waiting);
                if(sampled_shadows.valid && motion_pending.mission==FPS_MOTION_SHIBUYA_FIRST) {
                    FpsShadowPacing *s=&p->shadow[now-present_vblank>2u];
                    s->samples++;s->before_fence_us+=(unsigned)(waiting-motion_sample_start);
                    s->fence_wait_us+=(unsigned)(done-waiting);s->shadow_cpu_us+=sampled_shadows.cpu_us;
                    s->world_triangles+=sampled_shadows.world;s->receiver_triangles+=sampled_shadows.receivers;
                    s->retained_city_vertices+=sampled_shadows.retained_vertices;
                }
            }
            motion_presented=motion_pending;
        } else motion_presented.mission=0;
#endif
#if JGR_VIEW_DIAGNOSTIC
        if (present_started && view_swap_valid) view_refreshes=now-present_vblank;
#endif
        present_vblank=now;present_started=1;
    } else {
        present_started=0;
#if JGR_RUNTIME_REPORTS
        motion_presented.mission=0;
#endif
    }
    draw_buffer=sceGuSwapBuffers();
#if JGR_VIEW_DIAGNOSTIC
    unsigned swapped=sceKernelGetSystemTimeLow();
    unsigned before=view_swap_valid ? waiting-view_last_swap : 0;
    unsigned logic=view_logic_valid ? waiting-view_next_logic_start : 0;
    /* An extra fence in this game loop can precede the next loop start. */
    view_probe_present(view_refreshes,before,done-waiting,logic<before ? logic : before);
    view_last_swap=swapped;
    view_swap_valid=pending_vsync;
    view_logic_valid=0;
#endif
#if JGR_RUNTIME_REPORTS
    sampled_shadows.valid=0;
    motion_sample_armed=motion_pending.mission && !(motion_presentations++&7u);
    if(motion_sample_armed)motion_sample_start=sceKernelGetSystemTimeLow();
#endif
#if JGR_DIAGNOSTICS || JGR_FPS_LOGGING || JGR_FPS_SUMMARY
    unsigned end=sceKernelGetSystemTimeLow();
#if JGR_DIAGNOSTICS || JGR_FPS_LOGGING
#if JGR_GRIND_FRAME_COST
    frame_cost_pacing(refreshes,resources_done-done,display_us);
#endif
    fps_profile_present(end,done-waiting,end-done);
#else
    fps_profile_present(end,0,0);
#endif
#endif
#if JGR_DIAGNOSTICS
    unsigned elapsed=end-(last_present ? last_present:pending_frame_start);
    last_present=end;
    profile.frames++;profile.ge_us+=done-waiting;profile.vblank_us+=end-done;
    if(elapsed>profile.max_frame_us)profile.max_frame_us=elapsed;
    if(capture_enabled && capture_pending.serial) {
        capture_completed=capture_pending;
        probe_complete(&capture_completed,waiting);
        capture_completed.ge_us=done-waiting;capture_completed.vblank_us=end-done;
        capture_completed.present_us=elapsed;capture_completed.span_us=end-pending_frame_start;
        if(capture_current.serial!=capture_pending.serial) {
            capture_completed.overlap_logic_us=frame_logic_us;
            for(int i=0;i<LOGIC_SECTIONS;i++)capture_completed.overlap_section_us[i]=capture_current.logic_section_us[i];
        }
        capture_pending.serial=0;
    }
#endif
    pending_present=0;
    hang_mark(phase);
}

void gfx_prepare_frame(void)
{
    if(begin_prepared)return;
#if JGR_FPS_LOGGING
    fps_profile_stop(sceKernelGetSystemTimeLow());
#endif
#if JGR_DIAGNOSTICS
    unsigned logic_done=sceKernelGetSystemTimeLow();
    if(logic_start){profile.logic_section_us[logic_current]+=logic_done-logic_start;
        if(capture_enabled)capture_current.logic_section_us[logic_current]+=logic_done-logic_start;}
    logic_start=0;frame_logic_us=frame_start ? logic_done-frame_start:0;
#endif
    gfx_wait_idle();
    begin_prepared=1;
}
void gfx_begin(void)
{
    gfx_prepare_frame();
    FPS_PHASE(FPS_CPU_DRAW+GFX_OTHER);
    ge_submit_reset();chars_frame_begin();stage_frame_begin();
#if JGR_DIAGNOSTICS
    render_start=sceKernelGetSystemTimeLow();
    section_start=render_start;section_current=GFX_OTHER;
    if(!frame_start)frame_start=render_start;
#endif
    list_capacity=WORLD_LIST_BYTES;
    replay_begin_context();
#if JGR_GEOMETRY_PROBE
    ge_writeback_defer(geometry_probe_begin_frame(),dlist);
#endif
    sceGuStart(GU_DIRECT,dlist);
    ge_writeback_begin(dlist);
    probe_begin();
    replay_begin_list();
}

void gfx_begin_split_list(enum GfxSceneList kind)
{
    gfx_begin(); /* fences the previous GE list before borrowing its tail */
    stage_forget_commands();
    list_capacity=sizeof dlist;
#ifdef JGR_TEST_ROOM_LIST_LIMIT
    if(JGR_TEST_ROOM_LIST_LIMIT<list_capacity)list_capacity=JGR_TEST_ROOM_LIST_LIMIT;
#endif
    gfx_room_list_active=kind;
}

void gfx_room_reserve(unsigned bytes)
{
    if(gfx_list_available()>=bytes)return;
    /* Finish this part before recycling its vertices. The next DIRECT list
       continues with the same GE registers, draw target, depth and stencil.
       Presentation, simulation and persistent packet pins remain per frame. */
#if JGR_GPU_REPLAY
    if(replay.recording)replay_error(REPLAY_OVERFLOW);
#endif
#if JGR_GPU_FOCUS
    gpu_focus_close();
#endif
    sceGuFinish();
#if JGR_GEOMETRY_PROBE
    ge_writeback_release();
#endif
    ge_writeback_end();
    unsigned phase=hang_mark(HANG_GE_WAIT);
    sceGuSync(0,0);
    hang_mark(phase);
    chars_forget_list_packets();
    sceGuStart(GU_DIRECT,dlist);
    ge_writeback_begin(dlist);
}

void gfx_end(void)
{
    gfx_end_vsync(1);
}
void gfx_end_vsync(int enabled)
{
    gfx_room_list_active=0;
    replay_finish_list();
#if JGR_DIAGNOSTICS
    unsigned submitted=sceKernelGetSystemTimeLow(),bytes=sceGuCheckList();
    profile.section_us[section_current]+=submitted-section_start;
    if(capture_enabled)capture_current.section_us[section_current]+=submitted-section_start;
#endif
    probe_finish_list();
#if JGR_GEOMETRY_PROBE
    geometry_probe_end_frame(ge_writeback_release());
#endif
    ge_writeback_end();
    replay_submitted(bytes+8u); /* SDK DIRECT FinishId appends FINISH + END. */
#if JGR_FPS_LOGGING
    fps_profile_stop(sceKernelGetSystemTimeLow());
#endif
    pending_present=1;pending_vsync=enabled;
#if JGR_VIEW_DIAGNOSTIC
    view_probe_submit();
#endif
#if JGR_RUNTIME_REPORTS
    if(motion_scene.mission && enabled) {
        motion_pending=motion_scene;
        if(motion_sample_armed)motion_submit_us=sceKernelGetSystemTimeLow()-motion_sample_start;
    } else motion_pending.mission=0;
    motion_scene.mission=0;
#endif
    fps_profile_submit();
#if JGR_GE_SCHEDULE_PROBE
    ge_schedule_submit();
#endif
#if JGR_DIAGNOSTICS
    pending_frame_start=frame_start;
    profile.logic_us+=frame_logic_us;
    profile.submit_us+=submitted-render_start;
    if(bytes>profile.max_list_bytes){profile.max_list_bytes=bytes;profile.max_list_capacity=list_capacity;}
    if(capture_enabled){capture_current.logic_us=frame_logic_us;capture_current.submit_us=submitted-render_start;
        capture_current.list_bytes=bytes;capture_current.list_capacity=list_capacity;capture_pending=capture_current;}
    if(capture_enabled)probe_submit(&capture_pending);
    frame_start=0;
#endif
    begin_prepared=0;

}

void gfx_mode3d(void)
{
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_FALSE);
    sceGuEnable(GU_CULL_FACE);
    sceGuFrontFace(GU_CW);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_TEXTURE_2D);
}

void gfx_mode2d(void)
{
    if(gfx_room_list_active)gfx_room_reserve(64u*1024u);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);
    sceGuDisable(GU_CULL_FACE);
    sceGuEnable(GU_BLEND);
    /* Source-material effects can leave additive or colour-factor blending
       selected. The HUD/letterbox pass owns its blend equation; black bars
       disappear if they inherit an additive scene object's equation. */
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuDisable(GU_TEXTURE_2D);
}

#include "title_smoothing.inc"
#include "world_resolution.inc"

void gfx_clear(unsigned int color)
{
    /* every frame must clear or the GE can hang on real hardware */
    sceGuClearColor(color);
    sceGuClearDepth(0);
    if(world_probe_viewport)sceGuScissor(0,0,SCR_W,SCR_H);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    if(world_probe_viewport)sceGuScissor(0,0,world_width,world_height);
}

#define VFMT (GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D)

void gfx_quad(float x, float y, float w, float h, unsigned int color)
{
    VertC *v = (VertC *)sceGuGetMemory(2 * sizeof(VertC));
    v[0].color = color; v[0].x = (short)x;       v[0].y = (short)y;       v[0].z = 0;
    v[1].color = color; v[1].x = (short)(x + w); v[1].y = (short)(y + h); v[1].z = 0;
    ge_submit_aux(GU_SPRITES, VFMT, 2, 0, v);
}

void gfx_colour_clamp(unsigned int maximum, unsigned int minimum, unsigned int overlay, int top, int bottom)
{
    /* PVR clamp registers BC/C0 (224fd6), expressed as two GE RGB
       min/max sprite passes. No readback, texture copy or CPU pixel loop.
       The caller has entered 2D; leave its ordinary alpha blend intact. */
    if ((maximum & 0xffffffu) != 0xffffffu) {
        sceGuBlendFunc(GU_MIN, GU_FIX, GU_FIX, 0xffffff, 0xffffff);
        gfx_quad(0, top, SCR_W, bottom-top, maximum | 0xff000000u);
    }
    if (minimum & 0xffffffu) {
        sceGuBlendFunc(GU_MAX, GU_FIX, GU_FIX, 0xffffff, 0xffffff);
        gfx_quad(0, top, SCR_W, bottom-top, minimum | 0xff000000u);
    }
    /* 0fd03c selects destination mode 10; 22a4c0 maps it to PVR
       factor ONE (TSP bits 26..28 = 1). The blue lift is additive. */
    if(overlay>>24) {
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xffffff);
        gfx_quad(0, top, SCR_W, bottom-top, overlay);
    }
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}

void gfx_quad_grad(float x, float y, float w, float h,
                   unsigned int tl, unsigned int tr,
                   unsigned int bl, unsigned int br)
{
    VertC *v = (VertC *)sceGuGetMemory(4 * sizeof(VertC));
    v[0].color = tl; v[0].x = (short)x;       v[0].y = (short)y;       v[0].z = 0;
    v[1].color = tr; v[1].x = (short)(x + w); v[1].y = (short)y;       v[1].z = 0;
    v[2].color = bl; v[2].x = (short)x;       v[2].y = (short)(y + h); v[2].z = 0;
    v[3].color = br; v[3].x = (short)(x + w); v[3].y = (short)(y + h); v[3].z = 0;
    ge_submit_aux(GU_TRIANGLE_STRIP, VFMT, 4, 0, v);
}

VertC *gfx_alloc_verts(int n)
{
    return (VertC *)sceGuGetMemory(n * sizeof(VertC));
}

void gfx_draw_sprites(VertC *v, int n)
{
    ge_submit_aux(GU_SPRITES, VFMT, n, 0, v);
}
