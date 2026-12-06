"""Exercise the production resource-handoff helpers without a PSP loader."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / 'psp/src/main.c').read_text()


def block(start):
    brace = SOURCE.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (SOURCE[end] == '{') - (SOURCE[end] == '}')
        end += 1
    return SOURCE[start:end]

def function(name):
    return block(re.search(r'static void ' + name + r'\([^;{}]*\)\n\{', SOURCE).start())


class GameplayMeLifecycleTests(unittest.TestCase):
    def test_intro_retirement_budget_and_one_attempt_per_handoff(self):
        # Only allocation, scene residency and logging are stubbed. Run the
        # actual helpers against the Love Shockers load/retirement sequence.
        stub = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "heap_budget.h"
#define JGR_LEVEL_SHADOWS 1
typedef struct {const char *name;} Record;
typedef struct {unsigned bytes;} GrindProps;
typedef struct {
    int me_visual_enabled, me_visual_prepared, me_scene_grind_attempted, campaign_error, result_scene;
    GrindProps *grind_props;
    struct {int phase;} ms;
    int scene,shadows;
    const Record *mrec;
} Level;
static int loading_active, required_ready, allocation_fails;
static unsigned heap, attempts, budget, logs, poses, closed, pose_closed;
static unsigned resident_bytes;
static unsigned shadow_reserves,shadow_trims;
static unsigned uncommitted,grind_attempts,grind_cancels,grind_budget;
static int valid_budget=1;
static int grind_allocation_fails;
static void shadow_frame_reserve(int *owner)
{
    assert(required_ready && !*owner && heap>=169664);
    *owner=1;heap-=169664;shadow_reserves++;
}
static void shadow_frame_trim(int *owner){*owner=0;shadow_trims++;}
static int sceneplay_resident(const int *s){return *s;}
static struct Heap {int fordblks;} mallinfo(void){return (struct Heap){(int)heap};}
HeapBudget heap_budget_read(unsigned available)
{return (HeapBudget){.valid=valid_budget,.uncommitted=uncommitted,.available=available+uncommitted};}
static void grind_props_me_open(GrindProps *g,unsigned bytes)
{
    if(!g || g->bytes)return;
    grind_attempts++;grind_budget=bytes;
    assert(bytes<=272u*1024u && bytes<=heap+uncommitted);
    if(grind_allocation_fails || !bytes)return;
    g->bytes=bytes;
    if(bytes>heap){uncommitted-=bytes-heap;heap=0;}else heap-=bytes;
}
static void grind_props_me_cancel(GrindProps *g){if(g->bytes)grind_cancels++;}
static void grind_props_me_close(GrindProps *g){if(g){heap+=g->bytes;g->bytes=0;}}
static void chars_pose_async_open(void)
{assert(required_ready);assert(heap>=24528);heap-=24528;poses++;}
static unsigned chars_me_pipeline_open(unsigned bytes)
{
    assert(required_ready);attempts++;budget=bytes;
    /* The budget is malloc's free list and what the uncommitted heap holds
       beyond 512 KiB, less 128 KiB. */
    unsigned spare=valid_budget && uncommitted>512u*1024u ? uncommitted-512u*1024u:0;
    assert(bytes<=heap+spare && heap+spare-bytes>=128u*1024u);
    if(allocation_fails)return 0;
    resident_bytes=bytes>384u*1024u ? 384u*1024u:bytes;
    if(resident_bytes>heap){uncommitted-=resident_bytes-heap;heap=0;}else heap-=resident_bytes;
    return resident_bytes;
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

    /* Hardware run 004 starts showing the Grind intro with 145,848 free
       in malloc and a further 4,685,824 bytes in its reserved PSP heap. */
    const Record square={"S6M01"};
    GrindProps grind={0};
    level=(Level){.me_visual_enabled=1,.scene=1,.mrec=&square,.grind_props=&grind};
    heap=145848;uncommitted=4685824;required_ready=0;loading_active=1;
    level_prepare_scene_scenery(&level);
    assert(!grind_attempts);
    loading_active=0;
    for(int i=0;i<471;i++){
        level_prepare_scene_scenery(&level);
        level_prepare_visual_pipeline(&level);
    }
    assert(grind_attempts==1 && grind.bytes==272u*1024u);
    assert(!level.me_visual_prepared && attempts==4);

    /* Gameplay owns its required banks before opening the crowd worker.
       A scene arena survives this handoff without a second allocation. */
    level.scene=0;required_ready=1;heap=764648;
    level_prepare_scene_scenery(&level);
    level_prepare_visual_pipeline(&level);
    assert(grind_attempts==1 && grind.bytes && attempts==5);
    level_retire_visual_pipeline(&level);
    assert(!grind.bytes && grind_cancels==1);

    /* A declined scene allocation gets a fresh chance when gameplay
       starts. The scene render loop must never spin on malloc failure. */
    level.scene=1;required_ready=0;grind_allocation_fails=1;
    for(int i=0;i<80;i++)level_prepare_scene_scenery(&level);
    assert(grind_attempts==2 && !grind.bytes);
    level.scene=0;required_ready=1;grind_allocation_fails=0;heap=764648;
    level_prepare_visual_pipeline(&level);
    assert(grind_attempts==3 && grind.bytes && attempts==6);
    level_retire_visual_pipeline(&level);
    assert(!grind.bytes && grind_cancels==2);

    /* On systems without an observed heap reservation, respect the
       smaller confirmed budget and keep the normal 128 KiB reserve. */
    valid_budget=0;level.scene=1;required_ready=0;heap=120u*1024u;
    level_prepare_scene_scenery(&level);
    assert(!grind.bytes && !grind_budget);
    level_retire_visual_pipeline(&level);
    heap=350u*1024u;level_prepare_scene_scenery(&level);
    assert(grind.bytes==222u*1024u && heap==128u*1024u);

    /* The crowd worker's buffer counts the uncommitted heap too, less
       512 KiB. A free list left small by the loads before it (an emulator
       trial of S2M02 on 2026-12-06: no buffer at all with 2.6 MiB free)
       does not decide alone. */
    level_retire_visual_pipeline(&level);
    level=(Level){.me_visual_enabled=1,.mrec=&shockers};
    valid_budget=1;required_ready=1;heap=100000;uncommitted=2500000;
    level_prepare_visual_pipeline(&level);
    assert(attempts==7 && budget==100000u-24528u+(2500000u-512u*1024u)-128u*1024u);
    assert(resident_bytes==384u*1024u && !heap && uncommitted==2500000u-(384u*1024u-(100000u-24528u)));
    level_retire_visual_pipeline(&level);
    /* With no more than those 512 KiB uncommitted, or where no heap
       reservation was observed, the free list alone counts, as before. */
    heap=459896;uncommitted=512u*1024u;
    level_prepare_visual_pipeline(&level);
    assert(attempts==8 && budget==304296 && resident_bytes==budget && heap==128u*1024u);
    level_retire_visual_pipeline(&level);
    valid_budget=0;heap=459896;uncommitted=2500000;
    level_prepare_visual_pipeline(&level);
    assert(attempts==9 && budget==304296 && resident_bytes==budget && heap==128u*1024u && uncommitted==2500000);
    puts("gameplay ME lifecycle checks passed");
}
'''
        self.run_probe(stub + function('level_open_grind_scenery') + '\n' +
                       function('level_prepare_scene_scenery') + '\n' +
                       function('level_retire_visual_pipeline') + '\n' +
                       function('level_prepare_visual_pipeline') + fixture)

    def run_probe(self, body):
        with tempfile.TemporaryDirectory(prefix='jgr-gameplay-me-') as tmp:
            source = Path(tmp) / 'probe.c'
            exe = Path(tmp) / 'probe'
            source.write_text(body)
            built = subprocess.run(['cc', '-std=c99', '-O1', '-g', '-Wall', '-Wextra',
                                    '-Werror', '-fsanitize=address,undefined',
                                    '-fno-sanitize-recover=all', '-I', str(ROOT/'psp/src'),
                                    str(source), '-o', str(exe)],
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
        view = SOURCE.index('grind_props_prepare_view(&grind_view')
        scenery = SOURCE.index('level_prepare_scene_scenery(&L);')
        submit = SOURCE.index('grind_props_me_offer(&grind_view')
        self.assertLess(scenery, view)
        self.assertLess(view, submit)
        for name, replacement in [('level_unload','chars_source_pages('),
                                  ('mission_begin','gameplay_audio_preload_finish('),
                                  ('level_retire_gameplay_resources','audio_free_player(')]:
            body = function(name)
            self.assertLess(body.index('level_retire_visual_pipeline('), body.index(replacement), name)

    def test_sign_clock_ownership_at_scene_handoff(self):
        scene = SOURCE.index('scene_frozen=sceneplay_tick(')
        play = SOURCE.index('if(!scene_frozen && !L.campaign_error) {', scene)
        self.assertIn('if(scene_frozen && !freeze)grind_props_animate_signs(L.grind_props,dt);',
                      SOURCE[scene:play])
        gameplay = block(play)
        self.assertIn('player_update(pl, &L.col, &ppad', gameplay)
        self.assertNotIn('grind_props_animate_signs(', gameplay)
        self.assertIn('grind_props_tick(L->grind_props,&L->pl)', block(SOURCE.index('static int traffic_tick(void *ctx)\n{')))

    def test_staged_intro_keeps_residents_while_city_camera_changes(self):
        stub = r'''
#include <assert.h>
#include <stdio.h>
typedef struct {struct {int id,phase;} vm; int resident;} Scene;
typedef struct {Scene scene; int *grind_props; int zones;} Level;
static int callbacks, placed;
static int sceneplay_resident(const Scene *s){return s->resident;}
static int grind_props_sector(int *previous,const int *zones,int sector)
{
    (void)zones;callbacks++;
    if(*previous==sector)return 0;
    *previous=sector;return 1;
}
static void setobj_sector(Level *l){(void)l;placed++;}
'''
        fixture = r'''
int main(void)
{
    /* These are the four successive skyline sectors visited in scene 97.
       The mission seeds its stage props in sector 10 before narration. */
    const int skyline[]={7,12,9,10};
    int resident_sector=10;
    Level level={.grind_props=&resident_sector,.scene={.vm={.id=97,.phase=0x11},.resident=1}};
    for(unsigned i=0;i<sizeof skyline/sizeof *skyline;i++){
        level_grind_camera_sector(&level,skyline[i]);
        assert(resident_sector==10 && !callbacks && !placed);
    }
    level.scene.resident=0;
    level_grind_camera_sector(&level,55);
    assert(resident_sector==55 && callbacks==1 && placed==1);
    level_grind_camera_sector(&level,55);
    assert(callbacks==2 && placed==1);
    level.scene.resident=1;level.scene.vm.id=98;
    level_grind_camera_sector(&level,7);
    assert(resident_sector==7 && callbacks==3 && placed==2);
    puts("intro resident checks passed");
}
'''
        self.run_probe(stub + function('level_grind_camera_sector') + fixture)
        camera = SOURCE.index('camera_sector=zone_of(&L.zones')
        tasks = SOURCE.index('level_grind_camera_sector(&L,camera_sector);', camera)
        city = SOURCE.index('stage_render_sector(&L.st,camera_sector);', camera)
        self.assertLess(tasks, city)


if __name__ == '__main__':
    unittest.main()
