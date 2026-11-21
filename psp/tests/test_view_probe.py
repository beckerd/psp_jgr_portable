"""The selected view policy belongs to its submitted PSP frame, across the GE fence."""
import unittest

from psp.tests import test_geometry_probe as helper

STUBS = [('pspiofilemgr.h', '''static int fail_sync;
static int sceIoSync(const char *drive,int flags) { return fail_sync ? -1 : 0; }
''')]
HARNESS = '''#include <assert.h>
#define JGR_VIEW_DIAGNOSTIC 1
#define JGR_FPS_LOGGING 0
#define JGR_DIAGNOSTICS 0
#include "view_probe.c"
const char *crash_build_id(void) { return "host"; }
static const float eye[3] = {1,2,3}, clip[16] = {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static void scene(void) { view_probe_begin_frame(); view_probe_scene(1,4,0,2,eye,clip); }
static void start(void) { view_probe_start(1,4,0,2,eye,clip); }
static void present(unsigned ticks) { view_probe_present(ticks, 24000, 4400, 9500); }
'''

class ViewProbeTests(unittest.TestCase):
    compile_run = helper.GeometryProbeTests.compile_run

    def test_pretrigger_shadow_phases_follow_presented_frame(self):
        self.compile_run(HARNESS + r'''
int main(void) {
    scene(); view_probe_submit(); present(2); /* prime the pacing history */
    view_probe_begin_frame(); view_probe_city_ready(); /* accepted from tick before the scene */
    view_probe_scene(1,4,0,2,eye,clip); view_probe_receiver_work(VIEW_RECEIVER_CAPTURE); view_probe_submit();
    scene(); view_probe_receiver_work(VIEW_RECEIVER_EXTEND); view_probe_city_submit(); view_probe_city_ready();
    view_probe_present(3, 23000, 12000, 6000); view_probe_submit();
    scene(); view_probe_receiver_work(VIEW_RECEIVER_HOLD); view_probe_city_submit();
    view_probe_present(4, 41000, 10000, 5000); view_probe_submit();
    scene(); present(2); view_probe_submit();
    scene(); present(3); /* fallback or absent pass has no receiver hook */
    start();
    assert(run.before.frames == 4);
    Totals capture = run.shadow_before[VIEW_RECEIVER_CAPTURE][CITY_READY];
    assert(capture.frames == 1 && capture.three == 1 && capture.logic == 6000);
    assert(capture.before_fence + capture.fence == 35000);
    Totals extension = run.shadow_before[VIEW_RECEIVER_EXTEND][CITY_READY | CITY_SUBMITTED];
    assert(extension.frames == 1 && !extension.two && !extension.three && extension.logic == 5000);
    assert(run.shadow_before[VIEW_RECEIVER_HOLD][CITY_SUBMITTED].two == 1);
    assert(run.shadow_before[VIEW_RECEIVER_UNTRACKED][0].three == 1);
    FILE *report = tmpfile(); assert(report); write_report(report); rewind(report);
    char line[1024]; unsigned groups = 0, observed = 0;
    while (fgets(line, sizeof line, report)) {
        if (!strncmp(line, "PRE_TRIGGER_SHADOW ", 19)) groups++;
        if (strstr(line, "receiver=capture city_me_submit=0 city_me_ready=1 work_us_total=35000") &&
            strstr(line, "hz30=0 hz20=1 slower=0") && strstr(line, "next_logic_us=6000")) observed++;
    }
    assert(groups == 4 && observed == 1); fclose(report);
}
''', STUBS)

    def test_pipeline_reversed_repeats_history_and_stable_target(self):
        self.compile_run(HARNESS + r'''
int main(void) {
    assert(!mkdir("data",0700)); assert(!mkdir("data/log",0700));
    FILE *previous = fopen("data/log/view_001.txt", "wb"); assert(previous); fclose(previous);
    for (unsigned i = 0; i < 41; i++) { scene(); view_probe_submit(); present(i < 11 ? 2 : 3); }
    start();
    assert(run.before.frames == 30 && fps(run.before) == 20);
    unsigned prior_mode = VIEW_NORMAL;
    for (unsigned frame = 0; frame < 10000 && view_probe_active(); frame++) {
        scene();
        unsigned this_mode = view_probe_mode();
        assert(view_probe_audio_bypass() == (this_mode == VIEW_NO_AUDIO_MIX));
        /* The next frame prepares before the pending scene is presented. */
        present(prior_mode == VIEW_NO_CITY || prior_mode == VIEW_NO_TESTED_DRAWS ? 2 : 3);
        assert(view_probe_mode() == this_mode);
        view_probe_submit();
        prior_mode = this_mode;
    }
    assert(!view_probe_active() && view_probe_needs_save() && view_probe_mode() == VIEW_NORMAL);
    for (unsigned i = 0; i < BLOCKS; i++) {
        assert(run.blocks[i].frames == SAMPLES);
        assert(block_mode(i) == block_mode(BLOCKS - 1 - i));
        if (block_mode(i) == VIEW_NO_CITY || block_mode(i) == VIEW_NO_TESTED_DRAWS)
            assert(run.blocks[i].two == SAMPLES);
        else assert(run.blocks[i].three == SAMPLES);
    }
    fail_sync = 1;
    view_probe_save();
    assert(run.state == SAVE_FAILED && run.published);
    assert(!view_probe_needs_save());
    char a[96], b[96];
    view_probe_status(a,b,sizeof a); assert(strstr(b,"retry"));
    start(); assert(!view_probe_active() && view_probe_needs_save());
    fail_sync = 0;
    view_probe_save();
    assert(run.hits == 1 && run.best == VIEW_NO_CITY && run.slot == 2);
    assert(result(VIEW_NO_CITY).base_fps == 20 && result(VIEW_NO_CITY).trial_fps == 30);
    FILE *out = fopen("data/log/view_002.txt", "rb"); assert(out);
    char line[1024]; unsigned blocks=0, modes=0, history_ok=0, end=0;
    while (fgets(line,sizeof line,out)) {
        blocks += !strncmp(line,"BLOCK ",6);
        modes += !strncmp(line,"RESULT ",7);
        history_ok |= strstr(line,"PRE_TRIGGER frames=30 refreshes=90 hz30=0 hz20=30") != NULL;
        end |= strstr(line,"single_switches_reaching_30=1 best=no_city_draw") != NULL;
    }
    assert(blocks == BLOCKS && modes == VIEW_MODE_COUNT-1 && history_ok && end); fclose(out);
    assert(view_probe_status(a,b,sizeof a) && strstr(a,"20.0 > 30.0") && strstr(b,"view_002"));
    assert(view_probe_browse(0) && run.page == 0 && run.display_frames == 210);
    assert(view_probe_browse(1) && view_probe_status(a,b,sizeof a));
    assert(strstr(a,"Before Triangle 20.0") && strstr(b,"0 of 30"));
    assert(view_probe_browse(-1) && view_probe_browse(-1) && view_probe_status(a,b,sizeof a));
    assert(strstr(a,"All tested draws off") && strstr(b,"Control"));
    for (unsigned i=0; i<220; i++) { scene(); view_probe_submit(); present(2); }
    assert(!view_probe_status(a,b,sizeof a));
    assert(view_probe_browse(1) && view_probe_status(a,b,sizeof a));
    view_probe_cancel(); assert(run.state == SAVED);
    start(); assert(run.before.frames == 0 && run.slot == 0);
}
''', STUBS)

    def test_drift_invalid_cadence_cancellation_and_bracketing(self):
        self.compile_run(HARNESS + r'''
int main(void) {
    float bad_eye[3]={1,2,4};
    start(); scene(); view_probe_submit(); view_probe_scene(1,4,0,2,bad_eye,clip);
    assert(run.stop == VIEW_MOVED && view_probe_needs_save() && view_probe_mode() == VIEW_NORMAL);
    present(2); assert(run.blocks[0].frames == 0);
    run.state = IDLE; start(); view_probe_scene(1,4,1,2,eye,clip);
    assert(run.stop == GAMEPLAY_CHANGED);
    run.state = IDLE; start(); scene(); view_probe_submit(); present(0);
    assert(run.stop == TIMING_INTERRUPTED);
    assert(!mkdir("data",0700));
    view_probe_save();
    assert(run.state == SAVED && run.slot == 1 && !view_probe_browse(0));
    FILE *partial = fopen("data/log/view_001.txt","rb"); assert(partial); fclose(partial);
    run.state = IDLE; start(); scene(); view_probe_submit();
    present(3); present(3); assert(run.age == 1);
    view_probe_cancel(); assert(run.stop == CANCELLED);
    run.state = IDLE; start();
    for (unsigned i = 0; i < BLOCKS; i++) {
        Totals *t = &run.blocks[i];
        unsigned mode = block_mode(i);
        for (unsigned j=0; j<SAMPLES; j++) {
            unsigned refreshes = (mode == VIEW_NO_CITY && i < BLOCKS / 2) ||
                                  mode == VIEW_NO_TAGS || mode == VIEW_NO_SHADOWS ? 2 : 3;
            if (mode == VIEW_NO_SHADOWS && j == 0) refreshes = 8;
            if (i == 2 * VIEW_NO_TAGS) refreshes = 2; /* following control improved too */
            add(t,(Interval){refreshes,27000,1000,9000});
        }
    }
    assert(result(VIEW_NO_CITY).at_target == 1);
    assert(result(VIEW_NO_TAGS).at_target == 1);
    assert(result(VIEW_NO_SHADOWS).at_target == 0); /* a long stall lowers actual fps */
    summarize(); assert(!run.hits);
}
''', STUBS)
