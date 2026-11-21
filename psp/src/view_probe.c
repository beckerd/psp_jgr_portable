#include "view_probe.h"
#if JGR_VIEW_DIAGNOSTIC
#include "crash.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pspiofilemgr.h>

enum { HISTORY = 30, SETTLE = 4, SAMPLES = 16, BLOCKS = 4 * (VIEW_MODE_COUNT - 1) + 1 };
enum State { IDLE, RUNNING, SEALED, SAVED, SAVE_FAILED };
enum Stop { COMPLETE, CANCELLED, VIEW_MOVED, GAMEPLAY_CHANGED, TIMING_INTERRUPTED };
enum Source { NONE, ORDINARY_FRAME, TEST_FRAME };
enum { CITY_SUBMITTED = 1, CITY_READY = 2, CITY_WORK_STATES = 4 };

typedef struct {
    unsigned refreshes, before_fence, fence, logic;
    enum ViewReceiverWork receiver;
    unsigned city_work;
} Interval;
typedef struct {
    unsigned frames, refreshes, two, three, before_fence, fence, logic;
} Totals;
typedef struct {
    unsigned stage, mission, set;
    int zone;
} Location;
typedef struct {
    enum Source source;
    unsigned block;
    enum ViewReceiverWork receiver;
    unsigned city_work;
} Ticket;
static struct {
    enum State state;
    enum Stop stop;
    Location where;
    float eye[3], clip[16];
    unsigned block, age, render_mode, slot, best, hits, page, display_frames;
    char first[80], second[80];
    int best_at_target, baseline_at_target, published, write_error;
    Totals before, blocks[BLOCKS];
    Totals shadow_before[VIEW_RECEIVER_WORK_COUNT][CITY_WORK_STATES];
} run;
static struct {
    Location where;
    Interval samples[HISTORY];
    unsigned count, next;
    int primed;
} history;
static Ticket building, submitted;
static unsigned frame_city_work;
static int audio_bypass __attribute__((aligned(4)));
int view_probe_audio_bypass(void) { return __atomic_load_n(&audio_bypass, __ATOMIC_RELAXED); }
static void select_render_mode(unsigned mode)
{
    run.render_mode = mode;
    __atomic_store_n(&audio_bypass, mode == VIEW_NO_AUDIO_MIX, __ATOMIC_RELAXED);
}
typedef char ViewProbeBudget[(sizeof run + sizeof history + 2 * sizeof(Ticket) <= VIEW_PROBE_BYTES) ? 1 : -1];

static unsigned block_mode(unsigned block)
{
    if (!(block & 1u)) return VIEW_NORMAL;
    unsigned trial = block / 2 + 1;
    return trial < VIEW_MODE_COUNT ? trial : 2 * VIEW_MODE_COUNT - 1 - trial;
}
unsigned view_probe_mode(void) { return run.render_mode; }
int view_probe_active(void) { return run.state == RUNNING; }
int view_probe_needs_save(void) { return run.state == SEALED; }

static void add(Totals *t, Interval f)
{
    t->frames++;
    t->refreshes += f.refreshes;
    t->two += f.refreshes == 2;
    t->three += f.refreshes == 3;
    t->before_fence += f.before_fence;
    t->fence += f.fence;
    t->logic += f.logic;
}
static void reset_history(void)
{
    history.count = history.next = 0;
    history.primed = 0;
}
static void stop(enum Stop reason)
{
    if (run.state == RUNNING) {
        run.state = SEALED;
        run.stop = reason;
    }
    select_render_mode(VIEW_NORMAL);
    building.source = submitted.source = NONE;
    reset_history();
}
void view_probe_cancel(void) { stop(CANCELLED); }
void view_probe_start(unsigned stage, unsigned mission, unsigned set, int zone,
                      const float eye[3], const float clip[16])
{
    if (run.state == SAVE_FAILED) { run.state = SEALED; return; }
    if (run.state == SEALED || run.state == RUNNING) return;
    memset(&run, 0, sizeof run);
    run.state = RUNNING;
    run.where = (Location){ stage, mission, set, zone };
    memcpy(run.eye, eye, sizeof run.eye);
    memcpy(run.clip, clip, sizeof run.clip);
    if (stage == history.where.stage && mission == history.where.mission && set == history.where.set) {
        for (unsigned i = 0; i < history.count; i++) {
            Interval sample = history.samples[i];
            add(&run.before, sample);
            add(&run.shadow_before[sample.receiver][sample.city_work], sample);
        }
    }
    reset_history();
    building.source = submitted.source = NONE;
}
static int same_camera(const float eye[3], const float clip[16])
{
    for (unsigned i = 0; i < 3; i++)
        if (!(fabsf(eye[i] - run.eye[i]) <= .5f)) return 0;
    for (unsigned i = 0; i < 16; i++)
        if (!(fabsf(clip[i] - run.clip[i]) <= (i < 12 ? .002f : 1.f))) return 0;
    return 1;
}
void view_probe_scene(unsigned stage, unsigned mission, unsigned set, int zone,
                      const float eye[3], const float clip[16])
{
    if (run.state == RUNNING) {
        if (stage != run.where.stage || mission != run.where.mission ||
            set != run.where.set || zone != run.where.zone) { stop(GAMEPLAY_CHANGED); return; }
        if (!same_camera(eye, clip)) { stop(VIEW_MOVED); return; }
        select_render_mode(block_mode(run.block));
        building = (Ticket){.source=TEST_FRAME, .block=run.block};
    } else {
        if (stage != history.where.stage || mission != history.where.mission || set != history.where.set) {
            reset_history();
            submitted.source = NONE;
        }
        history.where = (Location){ stage, mission, set, zone };
        building = (Ticket){.source=ORDINARY_FRAME};
    }
}
/* Called at the actual work sites. The ticket follows this GE list across
   the fence even if the next gameplay scene starts building first. */
void view_probe_receiver_work(enum ViewReceiverWork work) { building.receiver = work; }
/* A timed-out job can complete in shadow_frame_tick before view_probe_scene. */
void view_probe_begin_frame(void) { frame_city_work = 0; }
void view_probe_city_submit(void) { frame_city_work |= CITY_SUBMITTED; }
void view_probe_city_ready(void) { frame_city_work |= CITY_READY; }
void view_probe_submit(void)
{
    submitted = building;
    submitted.city_work = frame_city_work;
    frame_city_work = 0;
    building.source = NONE;
}
void view_probe_present(unsigned refreshes, unsigned before_fence_us, unsigned fence_us, unsigned next_logic_us)
{
    Ticket ticket = submitted;
    submitted.source = NONE;
    if (ticket.source == NONE) {
        reset_history();
        return;
    }
    /* A reset pacing clock, a non-vsynced frame, or a long interruption
       cannot describe a normal gameplay presentation. */
    int valid = refreshes >= 2 && refreshes <= 60 && before_fence_us <= 1000000 &&
                fence_us <= 1000000 && next_logic_us <= before_fence_us;
    Interval interval = {refreshes, before_fence_us, fence_us, next_logic_us, ticket.receiver, ticket.city_work};
    if (ticket.source == ORDINARY_FRAME) {
        if (run.state == SAVED && run.display_frames) run.display_frames--;
        if (!valid) { reset_history(); return; }
        if (history.primed) {
            history.samples[history.next] = interval;
            history.next = (history.next + 1) % HISTORY;
            if (history.count < HISTORY) history.count++;
        }
        history.primed = 1;
        return;
    }
    if (run.state != RUNNING || ticket.block != run.block) return;
    if (!valid) { stop(TIMING_INTERRUPTED); return; }
    if (++run.age <= SETTLE) return;
    Totals *t = run.blocks + run.block;
    add(t, interval);
    if (t->frames == SAMPLES) {
        run.age = 0;
        if (++run.block == BLOCKS) stop(COMPLETE);
    }
}
static double fps(Totals t) { return t.refreshes ? 60. * t.frames / t.refreshes : 0.; }
static double work_ms(Totals t) { return t.frames ? (t.before_fence + t.fence) / (1000. * t.frames) : 0.; }
static int near_target(Totals t) { return t.two * 16 >= t.frames * 15 && fps(t) >= 29.; }
typedef struct {
    double base_fps, trial_fps, work_gain, min_gain;
    unsigned repeats, improved, at_target;
} Result;

static Result result(unsigned mode)
{
    unsigned forward = 2 * mode - 1;
    const unsigned indices[] = {forward, BLOCKS - 1 - forward};
    Result r = {0};
    unsigned base_refresh = 0, trial_refresh = 0;
    r.min_gain = 100.;
    for (unsigned pass = 0; pass < 2; pass++) {
        unsigned i = indices[pass];
        Totals a = run.blocks[i-1], trial = run.blocks[i], b = run.blocks[i+1];
        if (a.frames != SAMPLES || b.frames != SAMPLES || trial.frames != SAMPLES) continue;
        r.repeats++;
        base_refresh += a.refreshes + b.refreshes;
        trial_refresh += trial.refreshes;
        r.work_gain += .5 * (work_ms(a) + work_ms(b)) - work_ms(trial);
        /* Compare to the faster adjacent control on EACH repeat. A switch
           cannot earn credit for merely landing on the upswing of a drift. */
        double gain = fps(trial) - fmax(fps(a), fps(b));
        if (gain < r.min_gain) r.min_gain = gain;
        if (gain >= 1.5) {
            r.improved++;
            if (near_target(trial) && !near_target(a) && !near_target(b)) r.at_target++;
        }
    }
    if (r.repeats) {
        r.base_fps = 60. * SAMPLES * 2 * r.repeats / base_refresh;
        r.trial_fps = 60. * SAMPLES * r.repeats / trial_refresh;
        r.work_gain /= r.repeats;
    } else r.min_gain = 0.;
    return r;
}
static void summarize(void)
{
    run.best = run.hits = run.best_at_target = 0;
    run.baseline_at_target = 1;
    for (unsigned i = 0; i < BLOCKS; i += 2)
        if (!near_target(run.blocks[i])) run.baseline_at_target = 0;
    double best_gain = -1.;
    for (unsigned mode = 1; mode < VIEW_MODE_COUNT; mode++) {
        if (view_mode_control(mode)) continue;
        Result r = result(mode);
        int meets = r.at_target == 2;
        run.hits += meets;
        if (r.improved != 2) continue;
        if (meets > run.best_at_target || (meets == run.best_at_target && r.min_gain > best_gain)) {
            run.best = mode;
            run.best_at_target = meets;
            best_gain = r.min_gain;
        }
    }
}
static const char *const stop_keys[] = {"complete", "cancelled", "camera_moved", "gameplay_changed", "timing_interrupted"};
static const char *const stop_labels[] = {"Complete", "Stopped", "Camera moved", "Scene changed", "Timing interrupted"};

static void write_totals(FILE *out, Totals t)
{
    fprintf(out, " frames=%u refreshes=%u hz30=%u hz20=%u slower=%u fps=%.2f work_ms=%.3f"
                 " before_fence_us=%u fence_wait_us=%u next_logic_us=%u\n",
            t.frames, t.refreshes, t.two, t.three, t.frames-t.two-t.three,
            fps(t), work_ms(t), t.before_fence, t.fence, t.logic);
}
static void write_report(FILE *out)
{
    fprintf(out, "JGR_VIEW_DIAGNOSTIC version=1 build=%s stage=%u mission=%u set=%u zone=%d\n",
            crash_build_id(), run.where.stage, run.where.mission, run.where.set, run.where.zone);
    fprintf(out, "CAMERA eye=%.7g,%.7g,%.7g clip=", run.eye[0], run.eye[1], run.eye[2]);
    for (unsigned i = 0; i < 16; i++) fprintf(out, "%s%.7g", i ? "," : "", run.clip[i]);
    fprintf(out, "\nMETHOD blocks=%u warmup=%u samples=%u repeats=2 live_simulation=1 mission_clock_held=1 gameplay_update_held_only_in_designated_control=1"
                 " capped_fps=30 refresh_hz_nominal=60\n", BLOCKS, SETTLE, SAMPLES);
    fputs("TIMING work_ms=mean_previous_swap_to_current_GE_fence_including_wait "
          "before_fence_us=total_previous_swap_to_fence_entry fence_wait_us=total_blocked_at_GE_fence "
          "next_logic_us=portion_of_before_fence_spent_in_following_game_loop_before_render "
          "pre_trigger_shadow=receiver_work_city_ME_enqueue_and_result_acceptance_for_presented_list "
          "hz30=two_refreshes hz20=three_refreshes slower=four_or_more\n"
          "RULE repeatable_gain=at_least_1.5_fps_over_both_adjacent_baselines_on_both_repeats "
          "reached_30=repeatable_gain_and_at_least_15_of_16_two_refreshes_and_mean_at_least_29_fps_on_each_repeat"
          "_while_each_adjacent_baseline_misses_target "
          "single_switches_can_overlap_physical_work work_gains_are_nonadditive "
          "live_actor_variation_possible visible_presence_not_instrumented\n"
          "PRE_TRIGGER", out);
    write_totals(out, run.before);
    static const char *const receiver_names[VIEW_RECEIVER_WORK_COUNT] = {"uncached_or_absent","capture","extend","hold"};
    for (unsigned phase = 0; phase < VIEW_RECEIVER_WORK_COUNT; phase++) {
        for (unsigned city = 0; city < CITY_WORK_STATES; city++) {
            Totals t = run.shadow_before[phase][city];
            if (!t.frames) continue;
            fprintf(out, "PRE_TRIGGER_SHADOW receiver=%s city_me_submit=%u city_me_ready=%u work_us_total=%u",
                    receiver_names[phase], !!(city & CITY_SUBMITTED), !!(city & CITY_READY), t.before_fence + t.fence);
            write_totals(out, t);
        }
    }
    for (unsigned i = 0; i < BLOCKS; i++) {
        Totals t = run.blocks[i];
        if (!t.frames) continue;
        fprintf(out, "BLOCK index=%u mode=%s", i, view_mode_name(block_mode(i)));
        write_totals(out, t);
    }
    for (unsigned m = 1; m < VIEW_MODE_COUNT; m++) {
        Result r = result(m);
        if (!r.repeats) continue;
        fprintf(out, "RESULT mode=%s control=%u repeats=%u normal_fps=%.2f trial_fps=%.2f"
                     " minimum_gain_fps=%.2f work_saved_ms=%.3f repeatable_gain=%u reached_30=%u\n",
                view_mode_name(m), view_mode_control(m), r.repeats, r.base_fps, r.trial_fps,
                r.min_gain, r.work_gain, run.stop == COMPLETE && r.improved == 2,
                run.stop == COMPLETE && r.at_target == 2);
    }
    fprintf(out, "END reason=%s completed_blocks=%u total_blocks=%u single_switches_reaching_30=%u best=%s\n",
            stop_keys[run.stop], run.block, BLOCKS, run.hits, run.best ? view_mode_name(run.best) : "none");
}
static void format_result(void);
void view_probe_save(void)
{
    if (run.state != SEALED) return;
    if (run.stop == COMPLETE) summarize();
    char path[48], temporary[52];
    struct stat st;
    int err = 0;
    if (!run.slot) {
        unsigned slot;
        for (slot = 1; slot <= 999; slot++) {
            snprintf(path, sizeof path, "data/log/view_%03u.txt", slot);
            if (stat(path, &st) < 0) {
                if (errno == ENOENT) run.slot = slot;
                else err = errno;
                break;
            }
        }
        if (slot > 999) err = ENOSPC;
    }
    if (!err && !run.published) {
        snprintf(path, sizeof path, "data/log/view_%03u.txt", run.slot);
        snprintf(temporary, sizeof temporary, "%s.tmp", path);
        FILE *out = fopen(temporary, "wb");
        /* Portable startup creates data/log in the application directory.
           Restore it if removed after startup; retain the capture on failure. */
        if (!out && errno == ENOENT && (mkdir("data/log", 0777) == 0 || errno == EEXIST))
            out = fopen(temporary, "wb");
        if (!out) err = errno;
        else {
            write_report(out);
            if (fflush(out) || ferror(out)) err = errno ? errno : EIO;
            if (fclose(out)) err = errno ? errno : EIO;
            if (!err) {
                if (rename(temporary, path)) err = errno;
                else run.published = 1;
            }
        }
    }
    if (!err) {
        char cwd[256];
        const char *drive = getcwd(cwd, sizeof cwd) && !strncmp(cwd, "ef0:", 4) ? "ef0:" : "ms0:";
        if (sceIoSync(drive, 0) < 0) err = EIO;
    }
    run.write_error = err;
    run.state = err ? SAVE_FAILED : SAVED;
    run.display_frames = 210;
    if (!err) format_result();
}
/* Result strings are formatted once per selection, outside the measured
   render loop, and disappear after several seconds of ordinary gameplay. */
static void format_result(void)
{
    char *first = run.first, *second = run.second;
    unsigned cap = sizeof run.first;
    first[0] = second[0] = 0;
    if (run.stop != COMPLETE) {
        snprintf(first, cap, "%s   Partial report view_%03u.txt", stop_labels[run.stop], run.slot);
    } else if (run.page == 1) {
        Totals base = run.blocks[0];
        if (run.before.frames) snprintf(first, cap, "Before Triangle %.1f FPS   Initial fixed view %.1f FPS",
                                        fps(run.before), fps(base));
        else snprintf(first, cap, "No prior gameplay sample   Initial fixed view %.1f FPS", fps(base));
        snprintf(second, cap, "Pre-trigger frames at 30 FPS  %u of %u", run.before.two, run.before.frames);
    } else if (run.page >= 2) {
        unsigned mode = run.page - 1;
        Result r = result(mode);
        snprintf(first, cap, "%s   %.1f > %.1f FPS", view_mode_label(mode), r.base_fps, r.trial_fps);
        const char *kind = r.at_target == 2 ? "Near 30 both times" : r.improved == 2 ? "FPS gain repeated" : "No repeated FPS gain";
        snprintf(second, cap, "%s   %.1f ms saved%s", kind, r.work_gain, view_mode_control(mode) ? "   Control" : "");
    } else {
        if (run.best) {
            Result best = result(run.best);
            snprintf(first, cap, "%s   %.1f > %.1f FPS", view_mode_label(run.best), best.base_fps, best.trial_fps);
        } else snprintf(first, cap, "%s", run.baseline_at_target ? "Normal view already at or near 30 FPS" : "No repeatable single-switch FPS gain");
        if(run.hits)
            snprintf(second, cap, "%u near 30 both times   view_%03u.txt   Square next   Circle back", run.hits, run.slot);
        else
            snprintf(second, cap, "Report view_%03u.txt   Square next   Circle back", run.slot);
    }
}
int view_probe_browse(int step)
{
    if (run.state != SAVED || run.stop != COMPLETE) return 0;
    if (!step) return 1;
    unsigned pages = VIEW_MODE_COUNT + 1;
    run.page = (run.page + (step > 0 ? 1 : pages-1)) % pages;
    run.display_frames = 210;
    format_result();
    return 1;
}
int view_probe_status(char *first, char *second, unsigned capacity)
{
    if (!capacity) return 0;
    first[0] = second[0] = 0;
    if (run.state == IDLE || (run.state == SAVED && !run.display_frames)) return 0;
    if (run.state == RUNNING) {
        /* Equal glyph counts in every measured mode. Keep longer component
           names for browsing after capture to avoid varying overlay cost. */
        snprintf(first, capacity, "View test %03u of %03u", run.block + 1, BLOCKS);
        snprintf(second, capacity, "Triangle to stop");
    } else if (run.state == SEALED) {
        snprintf(first, capacity, "Saving view test");
    } else if (run.state == SAVE_FAILED) {
        snprintf(first, capacity, "View report write failed %d", run.write_error);
        snprintf(second, capacity, "Triangle to retry");
    } else {
        snprintf(first, capacity, "%s", run.first);
        snprintf(second, capacity, "%s", run.second);
    }
    return 1;
}
#endif
