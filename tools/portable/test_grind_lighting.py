"""Fixed Grind Square lighting: source-table guards and original mesh colors."""
import collections
import ctypes as C
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TABLE = 0x2018a4 - 0x10000
BRIDGE = r'''
#include "portable_stage.c"
int profile(unsigned char *code,unsigned bytes,unsigned stage,unsigned city,double *out) {
 Stage s;memset(&s,0,sizeof s);s.code=code;s.exe.size=bytes;s.stage=stage;s.city=city;
 int error=fixed_city_light(&s);if(error)return error;
 for(unsigned i=0;i<3;i++){out[i]=s.fixed_light.rgb[i];out[3+i]=s.fixed_light.direction[i];}
 out[6]=s.fixed_light.diffuse;out[7]=s.fixed_light.ambient;return s.fixed_light_enabled;
}
int city(const char *gdi,const char *folder,const char *geometry,const char *owners) {
 JgrDisc *d=NULL;char error[256];if(jgr_disc_open(&d,gdi,error,sizeof error))return -1;
 FILE *a=fopen(geometry,"w+b"),*b=fopen(owners,"w+b");
 int result=a&&b?jgr_stage_city_geometry(d,6,folder,a,b):-1;
 if(a&&fclose(a))result=-1;if(b&&fclose(b))result=-1;jgr_disc_close(d);return result;
}
'''


def color_matches(packed, source):
    red, green, blue, alpha, tolerance = source
    return packed >> 24 == alpha and all(
        abs(((packed >> shift) & 255) - channel) <= tolerance
        for shift, channel in ((0, red), (8, green), (16, blue))
    )


def oriented_face(corners):
    # Starting a strip triangle at another corner retains its winding.
    return min(tuple(corners[i:] + corners[:i]) for i in range(3))


class GrindLighting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='jgr-grind-light-')
        cls.work = Path(cls.temp.name)
        source = cls.work / 'bridge.c'
        source.write_text(BRIDGE)
        names = ('portable_stage_pack', 'portable_models', 'portable_disc',
                 'portable_convert', 'portable_indexed', 'portable_scratch')
        subprocess.run(['cc', '-std=gnu99', '-O2', '-ffp-contract=off', '-Wall',
                        '-Wextra', '-Werror', '-shared', '-fPIC',
                        '-I' + str(ROOT / 'psp/src'), str(source),
                        *[str(ROOT / 'psp/src' / (n + '.c')) for n in names],
                        '-lm', '-o', str(cls.work / 'light.so')], check=True)
        cls.lib = C.CDLL(str(cls.work / 'light.so'))
        cls.lib.profile.argtypes = [C.c_void_p, C.c_uint, C.c_uint, C.c_uint, C.c_void_p]
        cls.lib.city.argtypes = [C.c_char_p] * 4

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def profile(self, data, stage=6, city=2):
        source = C.create_string_buffer(bytes(data))
        out = (C.c_double * 8)()
        return self.lib.profile(source, len(data), stage, city, out), tuple(out)

    def test_fixed_profile_requires_identical_finite_sector_entries(self):
        row = struct.pack('<8f', .8, .7, .6, -.2, -.5, 1, .65, .2)
        valid = bytes(TABLE) + row * 81
        self.assertEqual(self.profile(valid), (1, struct.unpack('<8f', row)))
        self.assertEqual(self.profile(valid[:-1])[0], -1)
        for index, value in ((0, math.nan), (3, math.inf), (6, -1), (7, 2)):
            damaged = bytearray(valid)
            for sector in range(81):
                struct.pack_into('<f', damaged, TABLE + sector * 32 + index * 4, value)
            self.assertEqual(self.profile(damaged)[0], -1)
        damaged = bytearray(valid)
        struct.pack_into('<f', damaged, TABLE + 80 * 32 + 28, .3)
        self.assertEqual(self.profile(damaged)[0], -1)
        damaged = bytearray(valid)
        for sector in range(81):
            struct.pack_into('<3f', damaged, TABLE + sector * 32 + 12, 0, 0, 0)
        self.assertEqual(self.profile(damaged)[0], -1)

    def test_only_grind_fixed_city_uses_the_profile(self):
        for stage in (1, 2, 3, 5):
            self.assertEqual(self.profile(b'', stage=stage)[0], 0)
        for city in (0, 1, 3, 4):  # movable objects, legacy, props, animated neon
            self.assertEqual(self.profile(b'', city=city)[0], 0)

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Original disc not supplied')
    def test_original_near_far_vertex_lighting(self):
        """Match every drawn vertex to independently decoded source normals.

        Verify triangle winding, UVs and source positions at both LODs.
        Source positions locate candidate normals at hard edges. Allow one
        channel unit for host arithmetic at quantization boundaries. Authored
        vertex colors must match exactly.
        """
        from disc import Disc
        sys.path.insert(0, str(ROOT / 'decompile/tools'))
        import ninjalib as nl
        import stage_render_assets as sr
        path = Path(os.environ['JGR_TEST_GDI'])
        with Disc(path) as disc:
            e = disc.entry('1ST_READ.BIN')
            exe = disc.extent(e.lba, e.size)
            e = disc.entry('JETRADIO/STAGE6.AFS')
            offset, size = struct.unpack_from('<2I', disc.extent(e.lba, 16), 8)
            skip = offset % 2048
            bank = disc.extent(e.lba + offset // 2048, skip + size)[skip:]
        s = sr.Source.__new__(sr.Source)
        s.exe, s.data = exe, bank
        s.image = bytearray(sr.SB - sr.EB + len(bank))
        s.image[:len(exe)], s.image[sr.SB - sr.EB:] = exe, bank
        geometry, owners = self.work / 'stage6.jgs', self.work / 'stage6.jrs'
        self.assertEqual(self.lib.city(os.fsencode(path), os.fsencode(self.work),
                                      os.fsencode(geometry), os.fsencode(owners)), 0)
        g, meta = geometry.read_bytes(), owners.read_bytes()
        catalog = {r['path']: r for r in json.loads((ROOT / 'tools/portable/asset_catalog.json').read_text())['files']}
        for p in (geometry, owners):
            self.assertEqual(hashlib.sha256(p.read_bytes()).hexdigest(), catalog[p.name]['sha256'])
        _, _, ns, nr = struct.unpack_from('<4s3I', meta)
        records = {}
        for i in range(nr):
            row = struct.unpack_from('<4H3fHHfI', meta, 32 + 16 * ns + 32 * i)
            records[row[-1]] = row
        _, oo, ob, ov, oi, _ = struct.unpack_from('<6I', g, 24)
        rgb = struct.unpack_from('<3f', exe, TABLE)
        direction = struct.unpack_from('<3f', exe, TABLE + 12)
        diffuse, ambient = struct.unpack_from('<2f', exe, TABLE + 24)
        length = math.sqrt(sum(x*x for x in direction))
        light = [x / length for x in direction]
        checked = collections.Counter()
        for tag, (table, near, far, stride, count, _) in sr.TABLES[6].items():
            for record in s.records(table, 81, stride, count):
                row = records[record['address']]
                for lod, roots in enumerate((near, far)):
                    first, objects = row[lod*2:lod*2+2]
                    if not roots or not objects:
                        continue
                    expected = collections.defaultdict(set)
                    reflection_expected = collections.defaultdict(set)
                    source_triangles = collections.Counter()
                    actual_triangles = collections.Counter()
                    root = s.words(roots + record['pid'] * 4)[0]
                    matrix = sr.placement_for(6, tag, record['pid'], record['pos'], record['ang'], record)
                    for node, m in sr.tree(s, root, matrix):
                        if not node['model'] or node['ev'] & 8:
                            continue
                        vl, pl = s.words(node['model'], 2)
                        if not vl or not pl:
                            continue
                        vertices = nl.parse_vlist(s.image, vl - sr.EB)
                        for texture, flags, material, triangle in nl.parse_plist(s.image, pl - sr.EB):
                            corners = []
                            for index, uv in triangle:
                                if index not in vertices:
                                    continue
                                pos, normal, color = vertices[index]
                                base = material if color is None else color
                                channels = [(base >> k) & 255 for k in (16, 8, 0)]
                                has_normal_light = normal is not None and color is None
                                lit = has_normal_light and not flags & 1
                                if has_normal_light:
                                    # 23471e -> 276000 submits global stage RGB
                                    # directly, without material diffuse RGB.
                                    diffuse_rgb = [255, 255, 255] if texture != 0xffff else channels
                                    world_normal = [sum(m[j*4+k]*normal[k] for k in range(3)) for j in range(3)]
                                    intensity = max(ambient, ambient - diffuse * sum(light[k]*world_normal[k] for k in range(3)))
                                    normal_rgb = [max(0, min(255, int(c*rgb[k]*intensity))) for k, c in enumerate(diffuse_rgb)]
                                # JGS stores binary32 positions; round after that
                                # conversion, including halfway decimal cases.
                                position = tuple(round(x, 3) for x in struct.unpack('<3f', struct.pack('<3f', *nl.xform(m, pos))))
                                rgba = (*(normal_rgb if lit else channels), base >> 24, int(lit))
                                expected[position].add(rgba)
                                # On the original textured-normal draw path,
                                # even reflection strips with bit 0 set receive
                                # the sector light. Vertex-colored strips keep
                                # the authored color.
                                if texture != 0xffff:
                                    reflection_expected[position].add(
                                        (*(normal_rgb if has_normal_light else channels),
                                         base >> 24, int(has_normal_light)))
                                corners.append((position, struct.pack('<2f', *uv)))
                            if len(corners) == 3:
                                source_triangles[oriented_face(corners)] += 1
                    for obj in range(first, first + objects):
                        fb, nb = struct.unpack_from('<2I', g, oo + obj*32 + 16)
                        for batch in range(fb, fb + nb):
                            vo, io, nv, ni, texture, flags = struct.unpack_from('<II4H', g, ob + batch*16)
                            indices = struct.unpack_from('<' + 'H'*ni, g, oi + io*2)
                            ids = set(indices)
                            if texture in (21, 22, 23) and flags & 8:
                                checked['lit_reflection_faces'] += ni // 3
                            for start in range(0, ni, 3):
                                corners = []
                                for index in indices[start:start+3]:
                                    u, v, _, x, y, z = struct.unpack_from('<2fI3f', g, ov + (vo+index)*24)
                                    if texture in (130, 131):
                                        # Recover the original sheet-25 UVN integers.
                                        # The mirrored grid spans two tiles. The
                                        # four-tile atlas has repeat and clamp regions
                                        # starting at columns 1 and 260, respectively.
                                        if texture == 130:
                                            u *= 2
                                        else:
                                            px = u * 512
                                            u = (px - (260 if px >= 260 else 1)) / 128
                                        self.assertTrue((u*256).is_integer() and (v*256).is_integer())
                                        # Ninja's converter-side oracle represents UVN
                                        # as signed integers / 255; the PVR uses / 256.
                                        u, v = u*256/255, v*256/255
                                    corners.append((tuple(round(p, 3) for p in (x, y, z)), struct.pack('<2f', u, v)))
                                actual_triangles[oriented_face(corners)] += 1
                            for index in ids:
                                _, _, color, x, y, z = struct.unpack_from('<2fI3f', g, ov + (vo+index)*24)
                                actual = tuple((color >> (k*8)) & 255 for k in range(4))
                                colors = reflection_expected if texture in (21, 22, 23) else expected
                                candidates = colors[tuple(round(v, 3) for v in (x, y, z))]
                                matches = [c for c in candidates if color_matches(color, c)]
                                self.assertTrue(matches, (hex(record['address']), lod, obj, batch, index, (x,y,z), actual, candidates, sorted(expected, key=lambda p: math.dist(p,(x,y,z)))[:2]))
                                checked['vertices'] += 1
                                checked['lit' if any(c[4] for c in matches) else 'unlit'] += 1
                    self.assertEqual(actual_triangles, source_triangles,
                                     f"Source triangle mismatch at {record['address']:#x}, {tag}, LOD {lod}")
                    checked['far_faces' if lod else 'near_faces'] += sum(actual_triangles.values())
        self.assertGreater(checked['lit'], 20000)
        self.assertGreater(checked['unlit'], 1000)
        self.assertEqual(checked['lit_reflection_faces'], 84)
        if os.environ.get('JGR_GRIND_LIGHT_REPORT'):
            Path(os.environ['JGR_GRIND_LIGHT_REPORT']).write_text(json.dumps(dict(checked), indent=2) + '\n')


if __name__ == '__main__':
    unittest.main()
