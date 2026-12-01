"""Desktop deployment receipts accepted by the real C startup/cache readers."""
import ctypes as C
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zlib

import bundle
import deploy_prepared as deploy
from install_plan import make_plan
from package import asset_manifest, write_identity

ROOT = Path(__file__).resolve().parents[2]


class DesktopDeploy(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.assets = self.root / 'prepared'
        self.assets.mkdir()
        self.target = self.root / 'game'
        self.rows = []
        for name, data in [('table.jsd', b'synthetic table'), ('nested/mesh.bin', bytes(range(256)) * 4097)]:
            path = self.assets / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            self.rows.append(dict(path=name, bytes=len(data), sha256=hashlib.sha256(data).hexdigest(), crc32=zlib.crc32(data)))
        self.registry = self.root / 'source_data_startup_registry.inc'
        self.registry.write_text('{"table.jsd",15u},\n')
        plan, _ = make_plan({'files': self.rows}, {r['path']: 'disc.bin' for r in self.rows}, conversions={})
        elf = bytearray(52)
        elf[:7] = b'\x7fELF\x01\x01\x01'
        struct.pack_into('<HH', elf, 16, 0xffa0, 8)
        struct.pack_into('<H', elf, 40, 52)
        inputs = []
        for name, data in zip(bundle.NAMES, [elf, elf, b'Notice', plan, elf]):
            p = self.root / name
            p.write_bytes(data)
            inputs.append(p)
        packed, _ = bundle.build(*inputs)
        self.eboot = self.root / 'release.pbp'
        self.eboot.write_bytes(struct.pack('<4s9I', b'\0PBP', 0x10000, *([40] * 7), 92) + elf + packed)
        self.backup_number = 0

    def install(self, verify_all=False, previous_rows=None, grind_signs_cache=None):
        self.backup_number += 1
        with patch.object(deploy.os, 'sync', create=True):
            return deploy.deploy(self.assets, self.eboot, self.target, self.rows,
                                 self.root / f'backup{self.backup_number}', self.registry, lambda _: None, verify_all, previous_rows, grind_signs_cache)

    def test_prepared_sign_cache_is_copied_and_corruption_rejected_before_mutation(self):
        image = bytearray(80)
        struct.pack_into('<3I', image, 0, 0x31505347, 2, len(image))
        checksum = 2166136261
        for value in image:
            checksum = ((checksum ^ value) * 16777619) & 0xffffffff
        struct.pack_into('<I', image, 16, checksum)
        cache = self.root / 'grind_signs.gsp'
        cache.write_bytes(image)
        report = self.install(grind_signs_cache=cache)
        installed = self.target / 'data/cache/grind_signs.gsp'
        self.assertEqual(installed.read_bytes(), image)
        self.assertFalse(report['saves_modified'])
        receipt = (self.target / 'data/cache/assets.checked').read_bytes()
        image[-1] ^= 1
        cache.write_bytes(image)
        with self.assertRaisesRegex(ValueError, 'checksum'):
            self.install(grind_signs_cache=cache)
        self.assertEqual((self.target / 'data/cache/assets.checked').read_bytes(), receipt)
        self.assertNotEqual(installed.read_bytes(), image)

    def change_mesh(self):
        previous = [dict(r) for r in self.rows]
        data = b'new prepared mesh'
        (self.assets / 'nested/mesh.bin').write_bytes(data)
        self.rows[1].update(bytes=len(data), sha256=hashlib.sha256(data).hexdigest(), crc32=zlib.crc32(data))
        plan, _ = make_plan({'files': self.rows}, {r['path']: 'disc.bin' for r in self.rows}, conversions={})
        (self.root / 'install.recipe').write_bytes(plan)
        packed, _ = bundle.build(*(self.root / name for name in bundle.NAMES[:5]))
        self.eboot.write_bytes(self.eboot.read_bytes()[:92] + packed)
        return previous

    def test_changed_release_only_checks_changed_assets(self):
        self.install()
        previous = self.change_mesh()
        identity = deploy.file_identity
        def forbid_unchanged_asset_reads(path):
            if path.name == 'table.jsd':
                self.fail('Unchanged destination asset was read: ' + str(path))
            return identity(path)
        with patch.object(deploy, 'file_identity', side_effect=forbid_unchanged_asset_reads):
            report = self.install(previous_rows=previous)
        self.assertEqual((report['assets_verified'], report['assets_reused'], report['assets_copied']), (1, 1, 1))
        self.assertEqual(report['asset_bytes_read'], previous[1]['bytes'])
        self.assertEqual((self.target / 'data/assets/nested/mesh.bin').read_bytes(), b'new prepared mesh')
        self.assertTrue(deploy.completed_assets(self.target.resolve(), asset_manifest(self.rows), len(self.rows)))

    def test_previous_catalog_requires_matching_installed_completion(self):
        self.install()
        previous = self.change_mesh()
        previous[0]['crc32'] ^= 1
        report = self.install(previous_rows=previous)
        self.assertEqual((report['assets_verified'], report['assets_reused']), (2, 0))

    def test_previous_catalog_does_not_override_missing_seal_or_verify_all(self):
        for force in (False, True):
            with self.subTest(force=force):
                self.install(verify_all=True)
                previous = [dict(r) for r in self.rows]
                if not force:
                    (self.target / 'data/cache/assets.checked').unlink()
                report = self.install(verify_all=force, previous_rows=previous)
                self.assertEqual((report['assets_verified'], report['assets_reused']), (2, 0))

    def test_first_install_and_incremental_update_preserve_assets_and_saves(self):
        report = self.install()
        self.assertEqual((report['assets_verified'], report['assets_copied']), (2, 2))
        # The card keeps a name without a folder in the sub-folder it selects.
        self.assertEqual(deploy.asset_location('table.jsd'), '03/table.jsd')
        self.assertEqual((self.target / 'data/assets/03/table.jsd').read_bytes(), b'synthetic table')
        self.assertFalse((self.target / 'data/assets/table.jsd').exists())
        saves = self.target / 'jgr_story.sav'
        saves.write_bytes(b'keep save')
        mesh = self.target / 'data/assets/nested/mesh.bin'
        stamp = mesh.stat().st_mtime_ns
        report = self.install()
        self.assertEqual((report['assets_verified'], report['assets_reused'], report['assets_copied']), (0, 2, 0))
        self.assertEqual(report['asset_bytes_read'], 0)
        self.assertEqual(mesh.stat().st_mtime_ns, stamp)
        self.assertEqual(saves.read_bytes(), b'keep save')
        self.assertEqual(report['files_written'][-1]['path'], 'data/cache/assets.checked')
        mesh.write_bytes(b'bad')
        report = self.install(verify_all=True)
        self.assertEqual(report['assets_copied'], 1)
        self.assertEqual((Path(report['backup']) / 'data/assets/nested/mesh.bin').read_bytes(), b'bad')
        self.assertEqual(mesh.read_bytes(), (self.assets / 'nested/mesh.bin').read_bytes())

    def test_failed_copy_cannot_leave_completion_record(self):
        self.install()
        (self.target / 'data/assets/nested/mesh.bin').unlink()
        (self.assets / 'nested/mesh.bin').write_bytes(b'wrong prepared input')
        with self.assertRaisesRegex(ValueError, 'verification failed'):
            self.install(verify_all=True)
        self.assertFalse((self.target / 'data/cache/assets.checked').exists())
        self.assertTrue((self.root / 'backup2/data/cache/assets.checked').is_file())

    def test_missing_completion_forces_verification_and_repairs_missing_asset(self):
        self.install()
        (self.target / 'data/cache/assets.checked').unlink()
        (self.target / 'data/assets/nested/mesh.bin').unlink()
        report = self.install()
        self.assertEqual((report['assets_verified'], report['assets_reused'], report['assets_copied']), (2, 0, 1))

    def test_completed_pack_does_not_open_individual_destination_assets(self):
        self.install()
        identity = deploy.file_identity
        def forbid_payload_reads(path):
            if path.parent.name == 'nested' or path.name == 'table.jsd':
                self.fail('Completed asset pack was read again: ' + str(path))
            return identity(path)
        with patch.object(deploy, 'file_identity', side_effect=forbid_payload_reads):
            self.assertEqual(self.install()['assets_reused'], 2)

    def test_interruption_before_completion_keeps_receipt_absent(self):
        self.install()
        replace = os.replace
        def interrupt(source, target):
            if Path(target).name == 'EBOOT.PBP':
                raise OSError('disconnected')
            replace(source, target)
        with patch.object(deploy.os, 'replace', side_effect=interrupt), self.assertRaisesRegex(OSError, 'disconnected'):
            self.install()
        self.assertFalse((self.target / 'data/cache/assets.checked').exists())

    def test_wrong_release_fails_before_touching_install(self):
        self.install()
        seal = self.target / 'data/cache/assets.checked'
        before = seal.read_bytes()
        self.rows[0]['crc32'] ^= 1
        with self.assertRaisesRegex(ValueError, 'does not match'):
            self.install()
        self.assertEqual(seal.read_bytes(), before)

    def test_destination_symlink_cannot_overwrite_outside_install(self):
        self.install()
        path = self.target / 'data/assets/nested/mesh.bin'
        path.unlink()
        outside = self.root / 'outside'
        outside.write_bytes(b'keep')
        path.symlink_to(outside)
        with self.assertRaisesRegex(ValueError, 'escapes'):
            self.install(verify_all=True)
        self.assertEqual(outside.read_bytes(), b'keep')

    def test_runtime_accepts_desktop_receipts_and_startup_tables(self):
        self.install()
        build = self.root / 'c'
        build.mkdir()
        write_identity(asset_manifest(self.rows), len(self.rows), build / 'identity.h')
        shutil.copyfile(self.registry, build / self.registry.name)
        shutil.copyfile(ROOT / 'psp/src/portable_startup_cache.c', build / 'cache.c')
        (build / 'bridge.c').write_text('''
#include "portable_assets.h"
#include "portable_bundle.h"
#include "portable_startup_cache.h"
#include <unistd.h>
#include <string.h>
int check(const char *root, unsigned roles) {
 if(chdir(root))return 1;
 PortableBundleResult bundle;
 if(portable_bundle_try_cached(root,&bundle) || bundle.reused!=roles || bundle.written)return 2;
 char path[PORTABLE_BUNDLE_PATH_MAX];
 if((portable_bundle_path(PORTABLE_BUNDLE_JPEG,path,sizeof path)==0)!=(roles==6))return 6;
 if(portable_assets_bootstrap())return 3;
 PortableStartupCache cache={0};
 if(portable_startup_cache_read(&cache,root))return 4;
 const void *data;size_t bytes;
 int bad=portable_startup_cache_view(&cache,"table.jsd",&data,&bytes)!=1 || bytes!=15 || memcmp(data,"synthetic table",15);
 portable_startup_cache_free(&cache);if(bad)return 5;
 /* The game finds each deployed asset where it looks for it on the PSP. */
 char asset[JGR_PORTABLE_PATH_MAX];
 if(portable_assets_resolve(asset,"table.jsd",0) || access(asset,R_OK))return 7;
 if(portable_assets_resolve(asset,"nested/mesh.bin",0) || access(asset,R_OK))return 8;
 return 0;
}
''')
        library = build / 'probe.so'
        subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-DJGR_PORTABLE_ASSETS=1', '-DJGR_BUNDLED_RUNTIME=1',
                        '-DJGR_ASSET_BUCKETED=1',
                        '-DJGR_PORTABLE_IDENTITY_HEADER="identity.h"', '-I' + str(build), '-I' + str(ROOT / 'psp/src'),
                        str(build / 'bridge.c'), str(build / 'cache.c'), str(ROOT / 'psp/src/portable_assets.c'),
                        str(ROOT / 'psp/src/portable_bundle.c'), '-o', str(library)], check=True)
        lib = C.CDLL(str(library))
        lib.check.argtypes = [C.c_char_p, C.c_uint]
        old = Path.cwd()
        try:
            self.assertEqual(lib.check(bytes(self.target), 5), 0)
            jpeg = self.root / 'jgr_jpeg.prx'
            jpeg.write_bytes((self.root / 'jgr_me.prx').read_bytes() + bytes(300000))
            packed, report = bundle.build(*(self.root / name for name in bundle.NAMES))
            self.eboot.write_bytes(self.eboot.read_bytes()[:92] + packed)
            self.assertEqual(self.install()['assets_reused'], 2)
            cached = self.target / 'data/cache/modules' / report['index_crc32'] / jpeg.name
            self.assertEqual(cached.read_bytes(), jpeg.read_bytes())
            self.assertEqual(lib.check(bytes(self.target), 6), 0)
        finally:
            os.chdir(old)


if __name__ == '__main__':
    unittest.main()
