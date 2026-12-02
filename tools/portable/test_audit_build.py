import unittest
from pathlib import Path
import tempfile
import hashlib
import json
import struct
from unittest.mock import patch
from audit_build import symbols, check_storage, check_setup_storage, source_binding, audit_split, digest, pbp_parts, check_release_config
from audit_build import firmware_imports, check_save_imports
import bundle
from build_device_setup import setup_sources, with_artwork


class SetupSourceClosure(unittest.TestCase):
    def test_absent_exported_legacy_include_is_not_an_admitted_input(self):
        with tempfile.TemporaryDirectory() as temporary:
            psp=Path(temporary)/'psp';source=psp/'src';source.mkdir(parents=True)
            for name in ('source_fmac.h','source_float_fast.h','stage_texture_usage.inc','crash.c','release_report.c'):
                (source/name).write_text('/* authored test header */\n')
            launcher=source/'portable_launcher.c'
            launcher.write_text('#if !JGR_PORTABLE_ASSETS\n#include "generated/source_data/legacy.inc"\n#endif\n')
            units,files,tables=setup_sources(psp)
            self.assertEqual(units,['crash.c','portable_launcher.c','release_report.c'])
            self.assertNotIn('generated/source_data/legacy.inc',files)
            self.assertEqual(tables,[])
            private=source/'generated/source_data/legacy.inc';private.parent.mkdir(parents=True)
            private.write_text('/* synthetic private payload marker */\n')
            with self.assertRaisesRegex(ValueError,'source directory'):setup_sources(psp)
            private.unlink()
            for target in ('../outside.h','generated/source_data/../outside.h',
                           'generated/source_data/..','generated/source_data/nested/file.h'):
                launcher.write_text('#include "'+target+'"\n')
                with self.assertRaisesRegex(ValueError,'source directory'):setup_sources(psp)
            launcher.write_text('#include "generated/source_data/legacy.inc"\n')
            private.symlink_to(source/'missing.inc')
            with self.assertRaisesRegex(ValueError,'source directory'):setup_sources(psp)


class AssetStorageAudit(unittest.TestCase):
    def test_release_rejects_probe_flags_and_stale_instrumented_objects(self):
        flags='-DJGR_RUNTIME_REPORTS=0 -DJGR_DIAGNOSTICS=0 -DJGR_FPS_LOGGING=0 -DJGR_VIEW_CAPTURE=0 -DJGR_PORTABLE_ASSETS=1 -DJGR_DEVICE_SETUP=0 -DJGR_BUNDLED_RUNTIME=1'
        gameplay = {'grind_static_draw': ('T',0,100), 'chars_grind_me_draw': ('T',100,100)}
        self.assertTrue(check_release_config(flags, gameplay)['passed'])
        for extra in ('-DJGR_SAVINGS_PROBE=1','-DJGR_VIEW_DIAGNOSTIC=1','-DJGR_TEST_FIXTURES=1','-DJGR_GRIND_FOCUS=1',
                      '-DJGR_GRIND_LOD_TRIALS=1','-DJGR_GRIND_VIEW_TRIALS=1','-DJGR_GRIND_ME_TRIALS=1',
                      '-DJGR_GRIND_ME_CADENCE_TRIALS=1','-DJGR_GRIND_FRAME_COST=1','-DJGR_GRIND_TOUR=1',
                      '-DJGR_GRIND_TEXTURE_TOUR=1','-DJGR_TEST_GRIND_ME=2','-DJGR_SHADOW_COST=1',
                      '-DJGR_FPS_LOGGING=1','-UJGR_DIAGNOSTICS'):
            with self.subTest(extra=extra),self.assertRaises(ValueError):check_release_config(flags+' '+extra,{})
        for name in ('hang_init','crash_init','release_report_prop_begin','fps_record_shadow_submission','fps_profile_phase','gang_cost_enter','savings_probe_sample','view_probe_present','grind_work','grind_me_work',
                     'grind_tour_start','frame_cost_pacing','grind_render_stats','chars_grind_me_profile','chars_grind_me_cpu_draw','grind_props_info'):
            with self.subTest(symbol=name),self.assertRaisesRegex(ValueError,'instrumentation'):
                check_release_config(flags,{name:('B',0,8192)})
        with self.assertRaisesRegex(ValueError,'test mission'):
            check_release_config(flags, gameplay, b'GRIND_TEST mission=%.15s')

    def module_importing(self, libraries):
        # The least an import table needs: library names, function ids, one
        # record per library and the section table that locates them.
        names = b''.join(name.encode() + b'\0' for name, _, _ in libraries)
        ids = b''.join(struct.pack('<%dI' % len(functions), *functions) for _, _, functions in libraries)
        base = 0x1000
        records, name_at, id_at = b'', base, base + len(names)
        for name, attribute, functions in libraries:
            records += struct.pack('<5I', name_at, attribute << 16, len(functions) << 16 | 5, id_at, 0)
            name_at += len(name) + 1
            id_at += 4 * len(functions)
        strings = b'\0.rodata\0.lib.stub\0.shstrtab\0'
        data = names + ids
        body = data + records + strings
        sections = [(0, 0, 0, 0, 0, 0),
                    (1, 1, 2, base, 52, len(data)),
                    (9, 1, 2, base + len(data), 52 + len(data), len(records)),
                    (19, 3, 0, 0, 52 + len(data) + len(records), len(strings))]
        header = b'\x7fELF' + bytes(12) + struct.pack('<HHIIIIIHHHHHH', 2, 8, 1, 0, 0, 52 + len(body), 0, 52, 0, 0, 40, len(sections), 3)
        return header + body + b''.join(struct.pack('<10I', *row, 0, 0, 0, 0) for row in sections)

    def test_release_game_must_import_the_save_hash_service(self):
        save = ('sceChnnlsv', 0x4009, (0xE7833020, 0xF21A1FCA, 0xC4C494F8))
        other = ('IoFileMgrForUser', 0x4001, (0x109F50BC, 0x810C4BC3))
        good = self.module_importing([other, save])
        self.assertEqual(firmware_imports(good), {'IoFileMgrForUser': (0x4001, other[2]), 'sceChnnlsv': (0x4009, save[2])})
        self.assertEqual(check_save_imports(good), dict(passed=True, library='sceChnnlsv', weak=True, functions=3))
        # What a link that drops unreferenced sections leaves: every other
        # library, and no record for the hand-written one.
        for label, libraries in (('dropped', [other]), ('none', []),
                                 ('not weak', [other, ('sceChnnlsv', 0x4001, save[2])]),
                                 ('a function short', [other, ('sceChnnlsv', 0x4009, save[2][:2])]),
                                 ('another function', [other, ('sceChnnlsv', 0x4009, save[2][:2] + (0xABFDFC8B,))])):
            with self.subTest(case=label), self.assertRaisesRegex(ValueError, 'save-hash service'):
                check_save_imports(self.module_importing(libraries))
        for broken in (b'', b'~PSP' + good[4:], good[:60]):
            with self.subTest(bytes=len(broken)), self.assertRaises(ValueError):
                check_save_imports(broken)

    def test_native_setup_accepts_only_selected_zero_initialized_matching_tables(self):
        game = {'motion': ('B', 0x8000000, 64), 'sound': ('B', 0x8000100, 16)}
        setup = {'motion': ('B', 0x9000000, 64)}
        self.assertEqual(check_setup_storage(game, setup, {'motion'}, game), (1, 64))
        with self.assertRaisesRegex(ValueError, 'memory boundary'):
            check_setup_storage(game, setup, set(), game)
        for kind in ('R', 'D', 'T'):
            with self.assertRaisesRegex(ValueError, 'not BSS'):
                check_setup_storage(game, {'motion': (kind, 0, 64)}, {'motion'}, game)
        with self.assertRaisesRegex(ValueError, 'ABI differs'):
            check_setup_storage(game, {'motion': ('B', 0, 128)}, {'motion'}, game)

    def test_accepts_only_zero_initialized_linked_storage(self):
        actual = symbols('data B 08804000 40\nother R 08804100 20\n')
        self.assertEqual(check_storage({'data'}, actual), 64)
        with self.assertRaisesRegex(ValueError, 'not BSS'):
            check_storage({'other'}, actual)
        with self.assertRaisesRegex(ValueError, 'missing'):
            check_storage({'missing'}, actual)

    def test_source_binding_ignores_outputs_but_tracks_source_identity_and_build_flags(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)/'psp'
            for folder in ('src','tools/meprx','tools/crashprx'):
                (root/folder).mkdir(parents=True)
            (root.parent/'decompile/tools').mkdir(parents=True,exist_ok=True)
            (root.parent/'decompile/tools/crash_build_id.py').write_text('# source fingerprint generator\n')
            (root/'Makefile').write_text('CFLAGS=-O2\n')
            (root/'src/main.c').write_text('int main(void){return 0;}\n')
            identity=root/'src/portable_asset_identity.h'
            identity.write_text('#define ASSET_CRC 123\n')
            before=source_binding(root)
            exports=root/'tools/meprx/exports.exp'
            exports.write_text('PSP_EXPORT_FUNC_HASH(module_stop)\n')
            self.assertNotEqual(source_binding(root),before)
            exports.unlink()
            for name in ('src/main.o','src/main.d','src/crash_build.inc','src/portable_asset_identity.h','EBOOT.PBP','original.jsd'):
                (root/name).write_text('generated output')
            self.assertEqual(source_binding(root),before)
            for name in ('src/main.c','Makefile'):
                path=root/name; old=path.read_text();path.write_text(old+'\n')
                self.assertNotEqual(source_binding(root),before)
                path.write_text(old)
            (root/'tools/meprx/job.c').write_text('int helper;\n')
            self.assertNotEqual(source_binding(root),before)

    def test_source_binding_rejects_links(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)/'psp'
            for folder in ('src','tools/meprx','tools/crashprx'):
                (root/folder).mkdir(parents=True)
            (root.parent/'decompile/tools').mkdir(parents=True,exist_ok=True)
            (root.parent/'decompile/tools/crash_build_id.py').write_text('# source fingerprint generator\n')
            (root/'Makefile').write_text('all:\n')
            (root/'src/linked.h').symlink_to(root/'Makefile')
            with self.assertRaisesRegex(ValueError,'Linked'):
                source_binding(root)

    def test_pbp_rejects_unreviewed_artwork_and_bad_offsets(self):
        offsets = [40, 44, 44, 44, 44, 44, 44, 96]
        data = b'\0PBP' + b'\0'*4 + struct.pack('<8I', *offsets) + b'SFO!' + b'X'*52 + b'bundle'
        self.assertEqual(pbp_parts(data), (b'X'*52, b'bundle'))
        for at, value in ((12, 43), (8, 39), (36, len(data))):
            bad = bytearray(data);struct.pack_into('<I', bad, at, value)
            with self.assertRaises(ValueError):pbp_parts(bad)

    def test_pbp_accepts_project_images_only_in_their_xmb_slots(self):
        root = Path(__file__).resolve().parents[2]
        data = b'\0PBP' + b'\0'*4 + struct.pack('<8I', 40, 44, 44, 44, 44, 44, 44, 48) + b'SFO!codebundle'
        packed, _ = with_artwork(data, root/'icon/ICON0.png', root/'icon/PIC1.png')
        self.assertEqual(pbp_parts(packed), (b'code', b'bundle'))
        offsets = struct.unpack_from('<8I', packed, 8)
        for slot in (1, 4):
            with self.subTest(slot=slot):
                changed = bytearray(packed)
                changed[offsets[slot]] ^= 1
                with self.assertRaisesRegex(ValueError, 'artwork'):
                    pbp_parts(changed)


class SplitAudit(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory();self.build = Path(self.temp.name)/'psp'
        self.setup = self.build/'.setup'
        for name in ('src', '.setup', 'tools/meprx', 'tools/crashprx'):
            (self.build/name).mkdir(parents=True)
        names = ('portable_assets.c', 'portable_assets.h', 'portable_asset_identity.h',
                 'source_fmac.h', 'source_float_fast.h', 'stage_texture_usage.inc', 'crash.c', 'release_report.c')
        rows = []
        for name in names:
            (self.build/'src'/name).write_text('/* authored fixture */\n')
            (self.setup/name).write_bytes((self.build/'src'/name).read_bytes())
            rows.append(dict(path='psp/src/'+name, sha256=digest(self.build/'src'/name)))
        (self.setup/'Makefile').write_text('CFLAGS=-O2\n')
        (self.setup/'portable_assets.d').write_text('portable_assets.o: portable_assets.c portable_assets.h\n')
        self.modules = {}
        for index, (elf, prx) in enumerate((('.setup/jgrsetup.elf', '.setup/jgrsetup.prx'),
                ('jgrview.elf', 'jgrview.prx'), ('tools/meprx/jgr_me.elf', 'jgr_me.prx'),
                ('tools/crashprx/jgr_crash.elf', 'jgr_crash.prx'))):
            data = bytearray(56);data[:7] = b'\x7fELF\x01\x01\x01'
            struct.pack_into('<HH', data, 16, 0xffa0, 8);struct.pack_into('<H', data, 40, 52)
            data[-1] = index
            (self.build/prx).write_bytes(data);(self.build/elf).write_bytes(b'authored ELF fixture'+bytes([index]))
            self.modules[str(self.build/elf)] = bytes(data)
        (self.build/'runtime-notices.txt').write_text('Authored test notice\n')
        (self.build/'install.recipe').write_bytes(b'authored test metadata')
        self.publish_bundle(rows)
        self.setup_symbols='module_start T c 4\nmodule_stop T 10 4\n__library_exports R 14 4\njgr_disc_open T 0 4\njgr_install_run T 4 4\njgr_replay_session_generate T 8 4\n'
        self.actual={'jgr_data_fixture':('B',0,4), '__wrap___libcglue_init':('T',16,4)}

    def publish_bundle(self, rows, jpeg=None):
        packed, report = bundle.build(self.build/'jgr_me.prx', self.build/'jgr_crash.prx',
            self.build/'runtime-notices.txt', self.build/'install.recipe', self.setup/'jgrsetup.prx', jpeg=jpeg)
        setup = (self.build/'jgrview.prx').read_bytes()
        pbp = b'\0PBP'+b'\0'*4+struct.pack('<8I',40,44,44,44,44,44,44,44+len(setup))+b'SFO!'+setup+packed
        (self.build/'EBOOT.PBP').write_bytes(pbp)
        (self.build/'portable_helpers.psar').write_bytes(packed);(self.setup/'runtime.psar').write_bytes(packed)
        receipt=dict(schema=2,architecture='game-main-converter-module',memory_model='PSP-1000',bundle=report,setup_sources=rows,
            eboot_sha256=digest(self.build/'EBOOT.PBP'),setup_elf_sha256=digest(self.setup/'jgrsetup.elf'),
            setup_makefile_sha256=digest(self.setup/'Makefile'))
        (self.setup/'build-receipt.json').write_text(json.dumps(receipt))

    def tearDown(self):self.temp.cleanup()

    def audit(self, mismatch=False):
        def generate(command, **kwargs):
            Path(command[2]).write_bytes(b'wrong module' if mismatch else self.modules[command[1]])
        with patch('audit_build.subprocess.check_output',return_value=self.setup_symbols), patch('audit_build.subprocess.run',side_effect=generate):
            return audit_split(self.build,'nm','prxgen',{'jgr_data_fixture'},self.actual,{'original_payload.inc'},1)

    def test_streaming_installer_entries_still_require_the_replay_writer(self):
        self.setup_symbols=self.setup_symbols.replace('jgr_install_run ', 'jgr_install_run_after_check ')
        self.setup_symbols=self.setup_symbols.replace('jgr_replay_session_generate ', 'jgr_replay_session_generate_with_copy ')
        self.assertEqual(self.audit()['bundle_roles'],[1,2,3,4,5])
        self.setup_symbols=self.setup_symbols.replace('jgr_replay_session_generate_with_copy ', 'unrelated_function ')
        with self.assertRaisesRegex(ValueError,'Missing setup converter/replay'):
            self.audit()

    def test_binds_both_executables_and_all_bundle_roles(self):
        result=self.audit()
        self.assertEqual(result['bundle_roles'],[1,2,3,4,5])
        self.assertEqual(result['setup_source_files'],8)
        self.assertEqual(result['setup_dependency_files'],1)
        self.assertEqual(result['game_prx_sha256'],digest(self.build/'jgrview.prx'))

    def test_binds_jpeg_decoder_to_sixth_role_and_rejects_static_link(self):
        jpeg = self.build/'jgr_jpeg.prx'
        jpeg.write_bytes((self.build/'jgr_me.prx').read_bytes() + b'jpeg fixture')
        elf = self.build/'tools/jpegprx/jgr_jpeg.elf'
        elf.parent.mkdir()
        elf.write_bytes(b'jpeg ELF fixture')
        self.modules[str(elf)] = jpeg.read_bytes()
        rows = json.loads((self.setup/'build-receipt.json').read_text())['setup_sources']
        self.publish_bundle(rows, jpeg=jpeg)
        result = self.audit()
        self.assertEqual(result['bundle_roles'], [1, 2, 3, 4, 5, 6])
        self.assertEqual(result['jpeg_elf_sha256'], digest(elf))
        for symbol in ('jpeg_start_decompress', 'jgr_picture_decode'):
            self.actual[symbol] = ('T', 0, 4)
            with self.assertRaisesRegex(ValueError, 'on-demand JPEG'):
                self.audit()
            del self.actual[symbol]
        self.modules[str(elf)] = b'different JPEG decoder'
        with self.assertRaisesRegex(ValueError, 'does not derive'):
            self.audit()

    def test_source_copy_or_recipe_changes_fail(self):
        for path in (self.setup/'portable_assets.c',self.build/'install.recipe',self.setup/'Makefile'):
            old=path.read_bytes();path.write_bytes(old+b'changed')
            with self.subTest(path=path.name),self.assertRaises(ValueError):self.audit()
            path.write_bytes(old)

    def test_private_setup_dependency_and_module_substitution_fail(self):
        path=self.setup/'portable_assets.d';old=path.read_text()
        path.write_text(old+'\nfixture.o: original_payload.inc\n')
        with self.assertRaisesRegex(ValueError,'Original data'):self.audit()
        path.write_text(old)
        with self.assertRaisesRegex(ValueError,'does not derive'):self.audit(mismatch=True)

    def test_game_importer_and_setup_asset_storage_fail(self):
        self.actual['jgr_replay_session_generate']=('T',4,4)
        with self.assertRaisesRegex(ValueError,'memory boundary'):self.audit()
        self.actual.pop('jgr_replay_session_generate')
        self.setup_symbols+='jgr_data_fixture B 12 4\n'
        with self.assertRaisesRegex(ValueError,'memory boundary'):self.audit()


if __name__ == '__main__':
    unittest.main()
