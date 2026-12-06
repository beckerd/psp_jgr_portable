"""Render output/state equivalence for pickup scopes and prop pass admission."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def legacy_city_fixture(case, name, assets, sources=(), defines=()):
    directory = os.environ.get('JGR_TEST_LEGACY_ASSETS') or os.environ.get('JGR_TEST_ASSETS')
    if not directory:
        case.skipTest('Set JGR_TEST_LEGACY_ASSETS to the split-geometry city banks')
    # Current banks already carry Dreamcast topology. Their no-op path has
    # separate coverage in test_authored_mesh.
    if not os.environ.get('JGR_TEST_LEGACY_ASSETS'):
        with (Path(directory) / assets[0]).open('rb') as bank:
            bank.seek(72)
            if bank.read(4) == b'JGA1':
                case.skipTest('Split-geometry fixture requires JGR_TEST_LEGACY_ASSETS')
    return RenderBatchingTests.fixture(case, name, assets, sources, defines, directory)


class RenderBatchingTests(unittest.TestCase):
    def fixture(self, name, assets, sources=(), defines=(), directory=None):
        with tempfile.TemporaryDirectory(prefix='jgr-render-batching-') as tmp:
            tmp = Path(tmp)
            stub = (ROOT / 'psp/tests/render_stubs/pspgu.h').read_text()
            stub = stub.replace('static struct { int enabled',
                                'static unsigned test_gu_calls,test_clut_loads;\nstatic struct { int enabled')
            stub = re.sub(r'(static inline [^{;]+\b(sceGu\w+)\([^;{]*\)\s*\{)',
                          lambda m: m[1] + 'test_gu_calls++;' +
                          ('assert(!point_prepass_active);' if name == 'stage_point_cache' else '') +
                          ('test_clut_loads++;' if m[2] == 'sceGuClutLoad' else ''), stub)
            (tmp / 'pspgu.h').write_text(stub)
            main = (ROOT / 'psp/src/main.c').read_text()
            start = main.index('static void can_draw(')
            end = main.index('/* Rival paint mist:', start)
            loop = main[start:end]
            reference = (ROOT / 'psp/tests/pickup_reference.inc').read_text()
            (tmp / 'pickup_loop.inc').write_text('#include "fps_render_detail.h"\n' + loop + reference)
            if name == 'stage_grind_tour_poses':
                tour = (ROOT / 'psp/src/grind_tour.c').read_text()
                player = (ROOT / 'psp/src/player.c').read_text()
                frustum = main.index('static void frustum_planes(')
                pieces = [
                    tour[tour.index('static const GrindTourView views[]'):tour.index('static const unsigned modes[]')].replace('views[]','tour_poses[]'),
                    player[player.index('static float bam_sin('):player.index('/* Shared PSP ROM access')],
                    player[player.index('float player_camera_focal('):player.index('static int dc_yaw(',player.index('float player_camera_focal('))],
                    main[main.index('static void m_identity('):main.index('static void m_lookat(')],
                    main[frustum:main.index('\n}', frustum)+2],
                ]
                (tmp / 'tour_poses.inc').write_text('\n'.join(pieces))
            if name == 'stage_distance':
                # Test-only switch: compare the old per-batch walk with
                # inherited current-frame containment on identical views.
                stage = (ROOT / 'psp/src/stage.c').read_text()
                needle = 'int distance=stage_distance_object_result(s,i,1);'
                self.assertEqual(stage.count(needle), 1)
                stage = stage.replace(needle,
                    'int distance=stage_distance_object_result(s,i,test_parent_proofs);')
                (tmp / 'stage.c').write_text('#define JGR_TEST_PARENT_PROOFS 1\n'
                    'static int test_parent_proofs=1;\n' + stage)
            if name == 'stage_frustum':
                stage = (ROOT / 'psp/src/stage.c').read_text()
                needle = 'unsigned reused=stage_frustum_rejected(i,boxes!=NULL);'
                self.assertEqual(stage.count(needle), 1)
                stage = stage.replace(needle, needle +
                    'if(reused==1)assert(!clip_math_sphere_visible(&p,o,o->r));'
                    'if(reused==2)assert(boxes && !clip_math_box_visible(&p,boxes[i].center,boxes[i].extent));')
                (tmp / 'stage.c').write_text('static int test_frustum_enabled=1;\n' + stage)
                proof = (ROOT / 'psp/src/stage_frustum.inc').read_text()
                needle = 'frustum_motion.active=0;'
                self.assertEqual(proof.count(needle), 1)
                proof = proof.replace(needle, needle + 'if(!test_frustum_enabled)return;')
                needle = 'frustum_work[4]++;return stage_frustum_result(entry);'
                self.assertEqual(proof.count(needle), 1)
                proof = proof.replace(needle,
                    'assert(stage_frustum_result(entry)==(!clip_math_box_visible(planes,center,extent) ? -1:'
                    '(int)clip_math_box_guard(planes,center,extent,63)));' + needle)
                (tmp / 'stage_frustum.inc').write_text(proof)
            if name == 'stage_current_motion':
                # Count the new path only in the host copy. The normal
                # renderer remains the ordered visible-geometry oracle.
                partial = (ROOT / 'psp/src/stage_partial_draw.inc').read_text()
                needle = '    draw_city_partial(s,batch,planes,guard,mask,&direct);return 1;'
                self.assertEqual(partial.count(needle), 1)
                partial = partial.replace(needle,
                    '    current_calls++;current_grouped+=groups!=NULL;'
                    'current_plain+=groups==NULL;current_live+=direct.live_spans!=0;\n' + needle)
                needle = 'emitted=stage_clip_keep_fan(&fans,clipped+used,emitted);'
                self.assertEqual(partial.count(needle), 1)
                partial = partial.replace(needle,
                    'JgsVert full[27];unsigned full_vectors=0;'
                    'unsigned expected=skyclip_triangle_inner(tri,planes,full,&full_vectors);'
                    'assert(emitted==expected && !memcmp(clipped+used,full,expected*sizeof *full));'
                    'assert(vectors<=full_vectors);current_saved_planes+=full_vectors-vectors;\n' + needle)
                (tmp / 'stage_partial_draw.inc').write_text(
                    'static unsigned current_calls,current_grouped,current_plain,current_live,current_saved_planes;\n' + partial)
                (tmp / 'stage.c').write_text((ROOT / 'psp/src/stage.c').read_text())
            if name == 'stage_prepare':
                # Compare identical current-frame inputs to the frozen old
                # finalizer, including deferred guards and overflow paths.
                stage = (ROOT / 'psp/src/stage.c').read_text()
                work = 'static struct {unsigned old_objects,new_objects,old_batches,new_batches,fused,fallback;} finish_work;\n'
                stage = stage.replace('#include "stage_draw_list.inc"', work + '#include "stage_draw_list_work.inc"')
                marker = 'void stage_prepare_draw(Stage *s,'
                self.assertEqual(stage.count(marker), 1)
                stage = stage.replace(marker, '#include "stage_finalize_check.inc"\n' + marker)
                stage = stage.replace('stage_finish_preparation(s);', 'finish_compare(s);')
                lists = (ROOT / 'psp/src/stage_draw_list.inc').read_text()
                begin = lists.index('static void stage_finish_preparation(')
                end = lists.index('static void draw_pass(', begin)
                fused = lists[begin:end]
                fused = fused.replace('for(unsigned at=0;at<input_count;at++) {',
                                      'for(unsigned at=0;at<input_count;at++) { finish_work.new_objects++;')
                fused = fused.replace('for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {',
                                      'for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) { finish_work.new_batches++;')
                (tmp / 'stage_draw_list_work.inc').write_text(lists[:begin] + fused + lists[end:])
                (tmp / 'stage.c').write_text(stage)
            if name == 'stage_occlusion':
                # Instrument host copies only: no counters/timers in the PSP build.
                visibility = (ROOT / 'psp/src/stage_visibility.inc').read_text()
                oracle = (ROOT / 'psp/tests/stage_occlusion_reference.inc').read_text()
                def instrument(text):
                    gate = 'for(unsigned at=0;at<scan_count;at++) {'
                    self.assertIn(gate, text)
                    text = text.replace(gate, gate + ' work.gate_objects++;', 1)
                    count = 'indices+=s->batch[b].n_idx;'
                    self.assertEqual(text.count(count), 1)
                    return text.replace(count, '{work.batch_reads++;' + count + '}')
                visibility = instrument(visibility)
                near = 'float near_w=visibility_dot(clip+12,box->center)+clip[15]-.2f;'
                self.assertEqual(visibility.count(near), 1)
                visibility = visibility.replace(near, 'work.depth_objects++;' + near)
                oracle = instrument(oracle)
                self.assertEqual(oracle.count('near_distance[i]=near_w;'), 1)
                oracle = oracle.replace('near_distance[i]=near_w;', 'work.depth_objects++;near_distance[i]=near_w;')
                (tmp / 'stage_occlusion_oracle.inc').write_text(oracle)
                (tmp / 'stage_visibility_work.inc').write_text(visibility)
                stage = (ROOT / 'psp/src/stage.c').read_text()
                (tmp / 'stage.c').write_text(stage.replace('#include "stage_visibility.inc"',
                                                          '#include "stage_visibility_work.inc"'))
            if name in ('stage_clip_rejection', 'stage_screen_cached', 'stage_point_cache'):
                stage = (ROOT / 'psp/src/stage.c').read_text()
                gate = 'if(clip_reject_enabled && visible && crossing) {'
                self.assertEqual(stage.count(gate), 1)
                stage = stage.replace(gate, 'if(test_group_rejection && clip_reject_enabled && visible && crossing) {')
                reject = 'if(!clip_math_sphere_visible(packed,&b->cx,radius))out[i]=-1;'
                self.assertEqual(stage.count(reject), 1)
                stage = stage.replace(reject, 'if(!clip_math_sphere_visible(packed,&b->cx,radius))'
                                      '{test_rejected_group(visible,b);out[i]=-1;}')
                if name == 'stage_point_cache':
                    needle = 'unsigned stamp=vfpu_profile_vertices_begin(),tested=0;'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, 'assert(!point_prepass_active && !point_prepass_math);point_prepass_active=1;point_prepass_calls++;memset(out,0xff,count*sizeof *out);' + needle)
                    needle = 'if(!math.active){render_math_scope_begin(&math);clip_math_load(packed);}'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, 'if(!math.active){assert(!point_prepass_math);point_prepass_math=1;point_prepass_borrows++;render_math_scope_begin(&math);clip_math_load(packed);}')
                    needle = 'render_math_scope_end(&math);vfpu_profile_vertices_end(stamp,tested);'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, 'assert(point_prepass_active && !!math.active==!!point_prepass_math);point_prepass_ends+=!!math.active;point_prepass_math=point_prepass_active=0;' + needle)
                    needle = 'a=codes[j-codes_start];b=codes[j-codes_start+1];c=codes[j-codes_start+2];'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, needle + 'assert((a|b|c)<4096u);')
                    needle = 'cache->index[slot]=index;cache->code[slot]=code;cache->known[slot]=mask;'
                    self.assertEqual(stage.count(needle), 2)
                    stage = stage.replace(needle, 'assert(code==point_oracle(vertices+index,point_current_guard,mask));' + needle)
                    needle = 'unsigned index=indices[i],slot=index&255;'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, 'point_index_reads++;' + needle)
                    needle = 'unsigned count=(run&STAGE_RUN_LENGTH)*3;'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, needle + 'run_skips++;run_skipped_triangles+=count/3;')
                    needle = 'unsigned slot=index&255;'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, 'point_index_reads++;' + needle)
                    needle = 'cache.reuse=point_cache_batch(s,batch,vertices,planes,guard,mask);'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, 'point_current_guard=guard;' + needle)
                    needle = 'point_cache_record(reuse,triangle,STAGE_RUN_SCREEN);return 1;'
                    self.assertEqual(stage.count(needle), 1)
                    stage = stage.replace(needle, 'point_reject_hits++;assert(point_reject_oracle(a,b,c,planes));' + needle)
                    needle = 'for(unsigned p=0;p<4;p++) {'
                    begin = stage.index('static inline int stage_triangle_trivially_outside(')
                    at = stage.index(needle, begin)
                    stage = stage[:at] + 'point_reject_math++;' + stage[at:]
                    runs = (ROOT / 'psp/src/stage_point_cache.inc').read_text()
                    needle = 'return (run&STAGE_RUN_KIND)|count;'
                    self.assertEqual(runs.count(needle), 1)
                    runs = runs.replace(needle, 'point_run_oracle(point_owner,e->batch,triangle,count,run&STAGE_RUN_KIND,view);' + needle)
                    (tmp / 'stage_point_cache_work.inc').write_text(runs)
                    stage = stage.replace('#include "stage_point_cache.inc"', '#include "stage_point_cache_work.inc"')
                (tmp / 'stage.c').write_text(stage)
            if name == 'animated_props':
                source = (ROOT / 'psp/src/charanim.c').read_text()
                (tmp / 'charanim.c').write_text(source)
                allocator = (ROOT / 'psp/src/char_material_cache.inc').read_text()
                needle = 'unsigned bits=material_cache_pins[at>>5]>>(at&31u);'
                self.assertEqual(allocator.count(needle), 1)
                (tmp / 'char_material_cache.inc').write_text('static unsigned test_cache_walks;\n' +
                    allocator.replace(needle, 'test_cache_walks++;' + needle))
                begin = source.index('void chars_draw_material_pass(')
                end = source.index('\nvoid chars_draw_material(', begin)
                reference = source[begin:end].replace('void chars_draw_material_pass(', 'void material_reference(')
                gate = '''    if(only_pass>=0) {
        plan=draw_plan_get(c,(unsigned)ci,plan_kind);
        if(!material_plan_has_pass(c,(unsigned)ci,plan_kind,(unsigned)only_pass,plan))return;
    }
'''
                self.assertEqual(reference.count(gate), 1)
                (tmp / 'material_reference.inc').write_text(reference.replace(gate, ''))
            if name in ('grind_signs_bounds','grind_instances','grind_components','grind_me_transport','grind_signs_static','grind_sign_lifecycle','grind_sign_cost','grind_sign_lod_trials'):
                source = (ROOT / 'psp/src/charanim.c').read_text()
                needle = 'static int draw_ge_skin_range(Chars *c,const JgcChar *ch,const JgcBatch *b,float mats[][16],GePalette *palette,unsigned limit,unsigned *next,unsigned *hint,GePacket *capture)\n{'
                self.assertEqual(source.count(needle), 1)
                (tmp / 'charanim.c').write_text(source.replace(needle, needle + '\n    return 0; /* CPU transform oracle for both bounds variants. */'))
            if name in ('kogane_bounds', 'kogane_batch', 'kogane_prepared', 'kogane_cadence'):
                (tmp / 'kogane_bounds_reference.inc').write_text(
                    (ROOT / 'psp/tests/kogane_draw_reference.inc').read_text())
            if name in ('stage_native_mesh', 'stage_native_mesh_all'):
                stage = (ROOT / 'psp/src/stage.c').read_text()
                hooks = '''
static int native_fail_allocation=-1,native_allocation_count;
static void *native_test_malloc(size_t bytes)
{return native_allocation_count++==native_fail_allocation ? NULL:malloc(bytes);}
static void *native_test_calloc(size_t count,size_t bytes)
{return native_allocation_count++==native_fail_allocation ? NULL:calloc(count,bytes);}
#define JGR_TEST_NATIVE_ALLOCATION 1
#define malloc native_test_malloc
#define calloc native_test_calloc
#include "stage_native_mesh.inc"
#undef malloc
#undef calloc
'''
                (tmp / 'stage.c').write_text(stage.replace('#include "stage_native_mesh.inc"', hooks))
            exe = tmp / name
            dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            # These programs compare the renderer's draws call by call as plain
            # triangle lists (render_batch_record.h). JGR_ACTOR_STRIPS only writes
            # a packet's index list again as strip runs; test_actor_strips.py
            # compares the two forms triangle by triangle for every model.
            command = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off',
                       '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                       '-ffunction-sections', '-fdata-sections', dead,
                       '-DJGR_PORTABLE_ASSETS=1', '-DJGR_ACTOR_STRIPS=0', '-I' + str(tmp), '-Ipsp/src',
                       '-Ipsp/tests', '-Ipsp/tests/stubs', '-Ipsp/tests/render_stubs',
                       '-include', 'psp/tests/host_hud_tables.h', f'psp/tests/{name}.c',
                       *sources, *defines, '-lm', '-o', str(exe)]
            built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            directory = directory or os.environ.get('JGR_TEST_ASSETS')
            args = [str(Path(directory) / n) for n in assets] if directory else []
            ran = subprocess.run([str(exe), *args], cwd=ROOT, capture_output=True, text=True, timeout=240 if name == 'stage_native_mesh_all' else 120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            print(ran.stdout.strip())

    def test_fragmented_pause_banks_preserve_each_draw_batch(self):
        self.fixture('char_storage_pages', [])

    def test_authored_city_mips_lossless_storage_and_sampler(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared JGM2 cities')
        self.fixture('stage_texture_mips', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)]+['stage6_obj.jgs'])

    def test_grind_single_tile_folds_and_spanning_repeat(self):
        self.fixture('stage_texture_reflection', [])

    def test_grind_address_keeps_original_visibility_and_sign_corrections(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets or not (Path(assets).parent/'cache/grind-city-address.bin').is_file():
            self.skipTest('Set JGR_TEST_ASSETS to a prepared game with Grind Square texture addressing')
        self.fixture('stage_texture_reflection', [str(Path(assets).absolute().parents[1])])

    def test_material_state_reuse_matches_previous_renderer(self):
        self.fixture('material_state', ['shibuya_gates.jgc', 'shibuya_doors.jgc',
                     'traffic1.jgc', 'paintspray.jgc', 'kogane_house.jgc', 'tagarrows.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_garage_cel_batching_preserves_lit_triangles(self):
        self.fixture('garage_cel', [])

    def test_original_actor_and_train_blend_layers(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared model banks')
        self.fixture('model_blend_layers', ['recruitmouth12.jgc', 'chars_compact.jgc',
                     'chars_roster.bin', 'benten_train.jgc', 'movie28.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_material_classification_preserves_exact_clipped_stream(self):
        self.fixture('material_classify', ['shibuya_gates.jgc', 'shibuya_doors.jgc',
                     'traffic1.jgc', 'paintspray.jgc', 'kogane_house.jgc', 'tagarrows.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_prop_bind_bounds_reject_before_preparation(self):
        self.fixture('prop_bounds', ['shibuya_gates.jgc','shibuya_doors.jgc',
                     'source_data_shibuya_gate_data.jsd','source_data_ptr_shibuya_door_data.jsd',
                     'zones1.bin','shibuya_doors.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c','psp/src/scene.c'])

    def test_kogane_closed_bounds_preserve_moving_and_breaking_geometry(self):
        self.fixture('kogane_bounds', ['kogane_house.jgc', 'source_data_ptr_kogane_house_data.jsd', 'zones2.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c','psp/src/fps_profile.c'],
                     ['-DJGR_SAVINGS_PROBE=1','-DJGR_GRIND_PROBE=1','-DJGR_FPS_LOGGING=1','-DJGR_DIAGNOSTICS=0'])

    def test_grind_sign_preparation_preserves_every_animation_frame(self):
        self.fixture('grind_signs_prepared', ['grind_signs.jgc', 'grind_signs.bin', 'grind_lifts.jgc'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_grind_static_world_geometry_and_animation(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        self.fixture('grind_signs_static', ['grind_signs.jgc', 'grind_signs.bin', 'source_data_player_fsca.jsd'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_optimized_grind_sign_cache_all_motion_bounds(self):
        bank = os.environ.get('JGR_TEST_GRIND_GSP')
        if not bank or not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set prepared assets and the optimized GSP')
        self.fixture('grind_signs_optimized', ['grind_signs.jgc','grind_signs.bin','source_data_player_fsca.jsd',bank],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_grind_occlusion_with_saved_hardware_cameras(self):
        view=os.environ.get('JGR_TEST_GRIND_VIEWS');bank=os.environ.get('JGR_TEST_GRIND_GSP')
        if not view or not bank or not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set prepared assets, sign cache and saved views')
        self.fixture('stage_grind_rejection',['stage6.jgs','grind_signs.bin',bank,'zones6.bin',view],['psp/src/zones.c'])

    def test_grind_sign_cost_views(self):
        view = os.environ.get('JGR_TEST_GRIND_VIEWS')
        bank = os.environ.get('JGR_TEST_GRIND_GSP')
        if not view or not bank:
            self.skipTest('Set JGR_TEST_GRIND_VIEWS and JGR_TEST_GRIND_GSP for work-count replay')
        self.fixture('grind_sign_cost', ['grind_signs.jgc', 'grind_signs.bin', 'source_data_player_fsca.jsd', bank, 'zones6.bin', view],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c', 'psp/src/zones.c'])

    def test_grind_far_city_cost_views(self):
        view=os.environ.get('JGR_TEST_GRIND_VIEWS');output=os.environ.get('JGR_TEST_GRIND_AUDIT')
        if not view or not output or not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set prepared assets, saved cameras and audit output')
        self.fixture('stage_grind_cost',['stage6.jgs',view,'zones6.bin',output],['psp/src/zones.c'])

    def test_grind_tour_filters_city_submissions(self):
        self.fixture('stage_grind_tour', [], defines=['-DJGR_GRIND_TOUR=1','-DJGR_FPS_LOGGING=1','-DJGR_DIAGNOSTICS=0'])

    def test_grind_textures_keep_building_geometry_and_other_samplers(self):
        self.fixture('stage_grind_texture_tour', [], defines=[
            '-DJGR_GRIND_TOUR=1', '-DJGR_GRIND_TEXTURE_TOUR=1',
            '-DJGR_FPS_LOGGING=1', '-DJGR_DIAGNOSTICS=0'])

    def test_grind_tour_real_city_submission_counts(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared Grind Square assets')
        self.fixture('stage_grind_tour_poses', ['stage6.jgs','zones6.bin'],
                     sources=['psp/src/zones.c'],
                     defines=['-DJGR_GRIND_TOUR=1','-DJGR_GRIND_TEXTURE_TOUR=1','-DJGR_FPS_LOGGING=1','-DJGR_DIAGNOSTICS=0',
                              '-include', 'psp/src/runtime_optimizations.h'])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'Grind Square placement banks and sector data required')
    def test_grind_sign_sector_lifecycle(self):
        self.fixture('grind_sign_lifecycle', ['grind_signs.jgc', 'grind_signs.bin', 'zones6.bin', 'set56_obj.bin', 'stage6.jrs'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c','psp/src/zones.c'],
                     ['-DJGR_SAVINGS_PROBE=1','-DJGR_GRIND_PROBE=1','-DJGR_FPS_LOGGING=1','-DJGR_DIAGNOSTICS=0'])

    def test_grind_sign_tight_bounds_preserve_clipped_geometry(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared Grind Square signs')
        self.fixture('grind_signs_bounds', ['grind_signs.jgc', 'grind_signs.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_grind_worker_matches_current_camera_and_animation(self):
        self.fixture('grind_render_worker', ['grind_signs.jgc','grind_signs.bin','grind_lifts.jgc'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_grind_piece_world_vertices_match_transform_and_light(self):
        self.fixture('grind_piece_cache', [], defines=['-DJGR_GRIND_PIECE_REUSE=1'])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'Grind light meshes and tasks required')
    def test_grind_light_worker_geometry_material_animation_and_depth(self):
        self.fixture('grind_light_worker', ['grind_lights.jgs', 'source_data_ptr_grind_props_data.jsd'],
                     ['psp/src/ped_render_job.c'], ['-include', 'psp/src/runtime_optimizations.h'])

    def test_grind_instance_reuse_preserves_animation_and_camera_changes(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared model banks')
        self.fixture('grind_instances', ['grind_signs.jgc','grind_signs.bin','grind_lifts.jgc',
                                       'chars_compact.jgc','playerlight.bin','spraymesh04.jgc','spraychar04.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_kogane_material_batching_preserves_every_animation_frame(self):
        self.fixture('kogane_batch', ['kogane_house.jgc', 'source_data_ptr_kogane_house_data.jsd', 'zones2.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_kogane_prepared_cache_and_nonblocking_me_ownership(self):
        self.fixture('kogane_prepared', ['kogane_house.jgc', 'source_data_ptr_kogane_house_data.jsd', 'zones2.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_kogane_staggered_snapshots_and_current_camera_shared_passes(self):
        self.fixture('kogane_cadence', ['kogane_house.jgc', 'source_data_ptr_kogane_house_data.jsd', 'zones2.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c'])

    def test_door_work_probe_preserves_draws_and_counts_scopes(self):
        self.fixture('prop_bounds', ['shibuya_gates.jgc','shibuya_doors.jgc',
                     'source_data_shibuya_gate_data.jsd','source_data_ptr_shibuya_door_data.jsd',
                     'zones1.bin','shibuya_doors.bin'],
                     ['psp/src/charpose.c','psp/src/ped_render_job.c','psp/src/pedestrian_me.c','psp/src/scene.c'],
                     ['-DJGR_PROP_WORK_PROBE=1'])

    def test_effects_fixed_pose_and_arrow_moving_view_equivalence(self):
        self.fixture('effects_preparation', ['paintspray.jgc', 'tagarrows.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_arrow_rejection_precedes_billboard_and_pose(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared tag arrows and spots')
        self.fixture('arrow_early', ['tagarrows.jgc', *[f'spots{i}.bin' for i in (1,2,3,5,6)]],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_arrow_centers_match_after_camera_position_and_mode_changes(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared tag arrows and spots')
        self.fixture('arrow_center', ['tagarrows.jgc', *[f'spots{i}.bin' for i in (1,2,3,5,6)]],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_pickup_order_materials_mixed_banks_drops_and_fade(self):
        self.fixture('pickup_batch', ['cans.jgc', 'healthpickups.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_placed_object_texture_addressing(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared city assets')
        self.fixture('placed_object_wrap', [f'stage{i}_obj.jgs' for i in (1, 2, 3, 5, 6)]+['grind_lights.jgs'])

    def test_prop_passes_clipping_uv_overrides_and_empty_models(self):
        self.fixture('prop_passes', [f'stage{i}_obj.jgs' for i in (1, 2, 3, 5, 6)]+['grind_lights.jgs'])

    def test_animated_empty_passes_and_idle_barrier_cache(self):
        self.fixture('animated_props', ['shibuya_gates.jgc', 'kogane_house.jgc',
                     'kogane_cover.jgc', 'benten_train.jgc', 'bantam_train.jgc',
                     'benten_openings.jgc', 'bantam_openings.jgc', 'shibuya_doors.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_bantam_window_lod_range_and_breaking(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared assets with the far window model')
        self.fixture('bantam_windows', ['bantam_openings.jgc', 'source_data_bantam_opening_data.jsd'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c', 'psp/src/scene.c'])

    def test_traffic_transform_and_material_reuse(self):
        self.fixture('traffic_render_reuse', [f'traffic{i}.jgc' for i in (1, 2, 3, 5, 6)],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c',
                      'psp/src/scene.c', 'psp/src/traffic_bounds.c'])

    def test_traffic_bypass_skips_render_work_and_restores_geometry(self):
        self.fixture('traffic_render_bypass', ['traffic1.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c',
                      'psp/src/scene.c', 'psp/src/traffic_bounds.c'])

    def test_static_placement_reuse_and_proxy_equivalence(self):
        self.fixture('static_placements', [])

    def test_city_preparation_early_boxes_and_candidate_lists(self):
        self.fixture('stage_prepare', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])

    def test_graffiti_backing_keeps_only_certified_detailed_meshes(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared city assets')
        self.fixture('stage_graffiti_lod', [f'stage{i}.{ext}' for i in (1, 2, 3, 5, 6) for ext in ('jgs', 'jrs', 'jvo')])

    def test_kogane_window_handoff_preserves_sector_range_and_other_city_lods(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared Kogane assets')
        self.fixture('stage_kogane_windows', ['stage2.jgs', 'stage2.jrs'])

    def test_city_sampler_source_verified_batches(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared city assets')
        self.fixture('stage_city_sampler', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])

    def test_shibuya_shelter_roof_mip_edges(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared city assets')
        self.fixture('stage_shelter_uv', [f'stage1.{ext}' for ext in ('jgs', 'jrs', 'jvo', 'jgm')])

    def test_city_forward_distance_bounds_and_saved_views(self):
        self.fixture('stage_distance', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])

    def test_city_frustum_certificates_during_motion_and_transitions(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared cities')
        self.fixture('stage_frustum', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)], ['psp/src/citysky.c'])

    def test_city_group_rejection_preserves_visible_triangles_while_moving(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared cities')
        self.fixture('stage_clip_rejection', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)], ['psp/src/citysky.c'])

    def test_city_screen_groups_preserve_cached_materials_and_moving_views(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared cities')
        self.fixture('stage_screen_cached', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)], ['psp/src/citysky.c'])

    def test_city_point_cache_preserves_moving_geometry_and_boundaries(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared cities')
        self.fixture('stage_point_cache', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)], ['psp/src/citysky.c'])

    def test_occlusion_work_preserves_moving_camera_visibility(self):
        self.fixture('stage_occlusion', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])

    def test_city_submission_bypass_preserves_preparation_and_props(self):
        self.fixture('stage_city_submission', [])

    def test_city_cpu_selective_scopes_preserve_rendering(self):
        self.fixture('stage_city_submission', [], defines=['-DJGR_CITY_HYPOTHESES=1'])

    def test_city_fps_scopes_without_full_diagnostics_preserve_rendering(self):
        self.fixture('stage_city_timing', [], defines=['-DJGR_DIAGNOSTICS=0',
                     '-DJGR_FPS_LOGGING=1', '-DJGR_CITY_TIMING=1'])

    def test_gpu_texture_override_preserves_geometry_depth_and_other_passes(self):
        self.fixture('stage_gpu_focus', [])

    def test_city_hunt_masks_cached_and_clipped_draws_only(self):
        self.fixture('stage_city_hunt', [])


if __name__ == '__main__':
    unittest.main()
