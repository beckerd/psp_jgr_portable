"""Exercise the production resource-handoff helpers without a PSP loader."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / 'psp/src/main.c').read_text()


def function(name):
    start = re.search(r'static void ' + name + r'\([^;{}]*\)\n\{', SOURCE).start()
    brace = SOURCE.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (SOURCE[end] == '{') - (SOURCE[end] == '}')
        end += 1
    return SOURCE[start:end]


class GameplayMeLifecycleTests(unittest.TestCase):
    def test_intro_retirement_budget_and_one_attempt_per_handoff(self):
        # Only allocation, scene residency and logging are stubbed. Run the
        # actual helpers against the Love Shockers load/retirement sequence.
        stub = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define JGR_LEVEL_SHADOWS 1
typedef struct {const char *name;} Record;
typedef struct {
    int me_visual_enabled, me_visual_prepared, campaign_error, result_scene;
    struct {int phase;} ms;
    int scene,shadows;
    const Record *mrec;
} Level;
static int loading_active, required_ready, allocation_fails;
static unsigned heap, attempts, budget, logs, poses, closed, pose_closed;
static unsigned resident_bytes;
static unsigned shadow_reserves,shadow_trims;
static void shadow_frame_reserve(int *owner)
{
    assert(required_ready && !*owner && heap>=169664);
    *owner=1;heap-=169664;shadow_reserves++;
}
static void shadow_frame_trim(int *owner){*owner=0;shadow_trims++;}
static int sceneplay_resident(const int *s){return *s;}
static struct Heap {int fordblks;} mallinfo(void){return (struct Heap){(int)heap};}
static void chars_pose_async_open(void)
{assert(required_ready);assert(heap>=24528);heap-=24528;poses++;}
static unsigned chars_me_pipeline_open(unsigned bytes)
{
    assert(required_ready);attempts++;budget=bytes;
    assert(bytes<=heap && heap-bytes>=128u*1024u);
    if(allocation_fails)return 0;
    resident_bytes=bytes>384u*1024u ? 384u*1024u:bytes;
    heap-=resident_bytes;return resident_bytes;
}
static void chars_me_pipeline_close(void){closed++;resident_bytes=0;}
static void chars_pose_async_close(void){assert(closed>pose_closed);pose_closed++;}
static void runtime_log(const char *fmt,...){(void)fmt;logs++;}
'''
        fixture = r'''
int main(void)
{
    const Record shockers={"S1M02"},gum={"S1M11"};
    Level level={.me_visual_enabled=1,.scene=1,.mrec=&shockers};
    heap=164312;loading_active=1;
    for(int i=0;i<100;i++)level_prepare_visual_pipeline(&level);
    assert(!attempts && !poses && !level.me_visual_prepared);
    loading_active=0;level_prepare_visual_pipeline(&level);assert(!attempts);
    level.scene=0;loading_active=1;
    level_prepare_visual_pipeline(&level);assert(!attempts);
    loading_active=0;required_ready=1;heap=459896;
    level_prepare_visual_pipeline(&level);
    assert(attempts==1 && poses==1 && logs==1 && budget==304296);
    assert(resident_bytes==budget && heap==128u*1024u);
    for(int i=0;i<100;i++)level_prepare_visual_pipeline(&level);
    assert(attempts==1 && poses==1 && logs==1);

    /* Later EVENT frees optional residency and re-arms the next handoff. */
    level_retire_visual_pipeline(&level);
    assert(!resident_bytes && !level.me_visual_prepared && closed==1 && pose_closed==1);
    level.scene=1;required_ready=0;
    level_prepare_visual_pipeline(&level);assert(attempts==1);
    level.scene=0;required_ready=1;heap=459896;allocation_fails=1;
    level_prepare_visual_pipeline(&level);
    for(int i=0;i<100;i++)level_prepare_visual_pipeline(&level);
    assert(attempts==2 && logs==2 && level.me_visual_prepared);
    level_retire_visual_pipeline(&level);heap=900000;allocation_fails=0;
    level_prepare_visual_pipeline(&level);
    assert(attempts==3 && resident_bytes==384u*1024u);
    level_retire_visual_pipeline(&level);

    /* Title/ending/final and failed/result phases cannot consume the pool. */
    level.me_visual_enabled=0;
    level_prepare_visual_pipeline(&level);assert(attempts==3);
    level.me_visual_enabled=1;level.campaign_error=1;
    level_prepare_visual_pipeline(&level);assert(attempts==3);
    level.campaign_error=0;level.ms.phase=1;
    level_prepare_visual_pipeline(&level);assert(attempts==3);
    level.ms.phase=0;level.result_scene=1;
    level_prepare_visual_pipeline(&level);assert(attempts==3);
    assert(!shadow_reserves && shadow_trims==3);
    level.mrec=&gum;level.result_scene=0;heap=459896;
    level_prepare_visual_pipeline(&level);
    assert(level.shadows && shadow_reserves==1 && attempts==4 && budget==134632);
    assert(resident_bytes==budget && heap==128u*1024u);
    level_prepare_visual_pipeline(&level);assert(shadow_reserves==1);
    level_retire_visual_pipeline(&level);
    assert(!level.shadows && shadow_trims==4);
    puts("gameplay ME lifecycle checks passed");
}
'''
        with tempfile.TemporaryDirectory(prefix='jgr-gameplay-me-') as tmp:
            source = Path(tmp) / 'probe.c'
            exe = Path(tmp) / 'probe'
            source.write_text(stub + function('level_retire_visual_pipeline') + '\n' +
                              function('level_prepare_visual_pipeline') + fixture)
            built = subprocess.run(['cc', '-std=c99', '-O1', '-g', '-Wall', '-Wextra',
                                    '-Werror', '-fsanitize=address,undefined',
                                    '-fno-sanitize-recover=all', str(source), '-o', str(exe)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=20)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)

    def test_runtime_prepares_after_banks_and_retires_before_replacement(self):
        # Guard the integration sites too: the helper alone cannot establish
        # that actual required resources precede it, or that borrowers retire.
        self.assertNotIn('level_prepare_visual_pipeline(', function('level_load'))
        self.assertNotIn('chars_me_pipeline_open(', function('level_load'))
        prepare = function('level_prepare_visual_pipeline')
        self.assertLess(prepare.index('shadow_frame_reserve('), prepare.index('chars_pose_async_open('))
        ready = SOURCE.index('if(audio_ready && !level_prepare_gameplay_resources(&L))')
        traffic = SOURCE.index('traffic_load_models(&L);', ready)
        visual = SOURCE.index('level_prepare_visual_pipeline(&L);', ready)
        player = SOURCE.index('gameplay_camera_bind(&L.follow', ready)
        self.assertLess(traffic, visual)
        self.assertLess(visual, player)
        self.assertEqual(SOURCE.count('level_prepare_visual_pipeline(&L);'), 1)
        for name in ('level_unload', 'mission_begin', 'level_retire_gameplay_resources'):
            body = function(name).split('{', 1)[1].lstrip()
            self.assertTrue(body.startswith('level_retire_visual_pipeline('), name)


if __name__ == '__main__':
    unittest.main()
