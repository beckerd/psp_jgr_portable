"""The tank's solid and body: the installer's tank_solid.bin against an independent reading
of the original trees, and the game's own reader on the converted file."""
import ctypes
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class TankConvert(unittest.TestCase):
    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Original disc not supplied')
    def test_solid_and_body(self):
        from disc import Disc
        with Disc(Path(os.environ['JGR_TEST_GDI'])) as d:
            e = d.entry('1ST_READ.BIN'); exe = d.extent(e.lba, e.size)
            e = d.entry('JETRADIO/ENEMY.AFS'); table = d.extent(e.lba, 2048)
            off, size = struct.unpack_from('<II', table, 8 + 19 * 8)
            skip = off % 2048; bank = d.extent(e.lba + off // 2048, size + skip)[skip:]
        rd = lambda fmt, a: struct.unpack_from(fmt, bank, a - 0x8ca00000)
        word = lambda a: struct.unpack_from('<I', exe, a - 0x8c010000)[0]

        # 0a1824: the solid of 1b61b8 is hull, turret and barrel, each node the only child of
        # the one before, none turned or scaled; the file keeps each part in its node's frame.
        parts = []; node = word(0x8c1b61b8)
        while node:
            kind, _, mesh = rd('<HHI', node)
            child, sibling = rd('<II', node + 60)
            self.assertEqual((kind, sibling, rd('<3i', node + 24), rd('<3f', node + 36)), (6, 0, (0, 0, 0), (1, 1, 1)))
            vb, pb, nv, np = rd('<IIHH', mesh); rows = []
            for p in range(np):
                idx, flags, mask, surf = rd('<IIHH', pb + p * 36 + 24)
                count = flags & 65535; ids = rd('<' + 'H' * (count + 2), idx)
                self.assertLess(max(ids), nv)
                verts = [rd('<3f', vb + i * 12) for i in ids]
                for i in range(count):
                    wind = bool(flags & 0x40000000) ^ (i & 1)
                    tri = (verts[i], verts[i + 1], verts[i + 2]) if wind else (verts[i], verts[i + 2], verts[i + 1])
                    rows.append((tuple(v for point in tri for v in point),
                                 (surf, mask, bool(flags & 0x80000000) | (0 if wind else 2), 4)))
            parts.append((rd('<3f', node + 12), rows)); node = child
        self.assertEqual([len(rows) for _, rows in parts], [42, 10, 7])
        # 0b6d5c: the body of 1b61b4 is one box at the tank's place; its node's second word
        # is the contact attribute (051f0c: 32 gets the vehicle reaction).
        node = word(0x8c1b61b4)
        kind, attribute, corners = rd('<HHI', node)
        self.assertEqual((kind, attribute, rd('<II', node + 60)), (4, 32, (0, 0)))
        self.assertEqual((rd('<3f', node + 12), rd('<3i', node + 24), rd('<3f', node + 36)), ((0, 0, 0), (0, 0, 0), (1, 1, 1)))
        box = rd('<24f', corners)

        with tempfile.TemporaryDirectory(prefix='jgr-tank-') as directory:
            work = Path(directory)
            bridge = work / 'convert.c'
            bridge.write_text('''#include "portable_world_convert.h"
int convert(const char *gdi,const char *name,const char *out){JgrDisc*d=0;char e[256];if(jgr_disc_open(&d,gdi,e,sizeof e))return -1;FILE*f=fopen(out,"wb");int r=f?jgr_world_convert(d,name,f):-1;if(f)fclose(f);jgr_disc_close(d);return r;}
''')
            subprocess.run(['cc', '-std=c11', '-O2', '-ffp-contract=off', '-shared', '-fPIC', '-Ipsp/src', str(bridge),
                            'psp/src/portable_world_convert.c', 'psp/src/portable_mission_convert.c',
                            'psp/src/portable_disc.c', '-lm', '-o', str(work / 'convert.so')], cwd=ROOT, check=True)
            lib = ctypes.CDLL(str(work / 'convert.so'))
            lib.convert.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p]
            out = work / 'tank_solid.bin'
            self.assertEqual(lib.convert(os.fsencode(os.environ['JGR_TEST_GDI']), b'tank_solid.bin', os.fsencode(out)), 0)
            data = out.read_bytes()

            # Numbers are compared as numbers: a zero's sign is not kept by the converter.
            self.assertEqual(data[:4], b'TNK1'); at = 4
            for place, rows in parts:
                self.assertEqual(struct.unpack_from('<3fI', data, at), (*place, len(rows))); at += 16
                for vertices, info in rows:
                    self.assertEqual(struct.unpack_from('<9f', data, at), vertices)
                    self.assertEqual(struct.unpack_from('<4H', data, at + 36), info); at += 44
            self.assertEqual(struct.unpack_from('<I24f', data, at), (attribute, *box)); at += 100
            self.assertEqual(at, len(data))

            # The game's reader takes the file, and every face that stops something is met.
            exe_path = work / 'tank-solid'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-ffp-contract=off', '-Ipsp/tests/stubs', '-Ipsp/src', 'psp/tests/tank_solid.c',
                            '-lm', '-o', str(exe_path)], cwd=ROOT, check=True)
            text = subprocess.run([str(exe_path), str(out)], cwd=work, check=True, capture_output=True, text=True).stdout
            self.assertIn('prepared tank solid: 59 triangles over 48 corners', text)
            self.assertIn('body attribute 32', text)
            self.assertIn('tank solid: ok', text)

            # A prepared installation holds the same bytes.
            if os.environ.get('JGR_TEST_ASSETS'):
                self.assertEqual((Path(os.environ['JGR_TEST_ASSETS']).resolve() / 'tank_solid.bin').read_bytes(), data)


if __name__ == '__main__':
    unittest.main()
