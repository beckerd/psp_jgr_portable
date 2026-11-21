"""CPU/ME sampler parity and resident heap measurements for a selected JCR roster."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "decompile/tools"))
from character_roster import archive


def small_source():
    # Fifty-one addressable models reference three clips and one mesh. Two
    # clips share a translation span and have different rotation keys.
    data = bytearray(80)
    def section(payload):
        data.extend(bytes(-len(data) % 16))
        at = len(data)
        data.extend(payload)
        return at

    models = b"".join(struct.pack("<4I4f16s", 0, 1, i % 3, 1, 0, 0, 0, 0, b"model")
                      for i in range(51))
    chars = section(models)
    bones = section(struct.pack("<hH3f3i3f2I", -1, 0, 1, 2, 3, 0, 0, 0, 1, 1, 1, 0, 1))
    batches = section(struct.pack("<2I4H", 0, 0, 1, 3, 0, 0))
    verts = section(bytes(28))
    indices = section(bytes(6))
    tex = section(bytes(16))
    motions = section(bytes(24))
    tables = len(data)
    for i in range(3):
        struct.pack_into("<II", data, motions + i * 8, 2, tables + i * 24)
        data.extend(struct.pack("<6I", 2 if i else 0, 0, 2 if i else 0,
                                24 + (i - 1) * 12 if i else 0, 0, 0))
    keys = section(struct.pack("<6f12h", -1, 2, 3, 1, -2, -3, *range(12)))
    pix = section(bytes(1025))
    struct.pack_into("<4H2I", data, tex, 1, 1, 0, 0, pix, pix + 1024)
    struct.pack_into("<4s16I", data, 0, b"JGC2", 51, 1, 1, 1, 3, 1, 3, chars, bones,
                     batches, verts, indices, tex, motions, keys, pix)
    digest = 2166136261
    for _ in range(24):
        digest = digest * 16777619 & 0xffffffff
    return bytes(data), struct.pack("<4s4I", b"PLT1", 1, 51, digest, 0) + bytes(20)


class RosterAnimations(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.temp.name)
        cls.exe = cls.work / "roster_animations"
        dead = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
        subprocess.run(["cc", "-O1", "-std=gnu99", "-ffp-contract=off",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-ffunction-sections", "-fdata-sections", dead, "-DCHAR_GE_SKINNING=1",
                        "-DJGR_PORTABLE_ASSETS=1", "-Ipsp/src", "-Ipsp/tests/stubs",
                        "-Ipsp/tests/render_stubs", "-include", "psp/tests/host_hud_tables.h",
                        "psp/tests/roster_animations.c", "psp/src/charpose.c",
                        "-lm", "-o", str(cls.exe)], cwd=ROOT, check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def run_loader(self, source, roster, mode, *masks):
        ran = subprocess.run([str(self.exe), str(source), str(roster), mode,
                              *(hex(mask) for mask in masks)], capture_output=True, text=True)
        self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
        return [json.loads(line) for line in ran.stdout.splitlines() if line.startswith("{")]

    def test_shared_private_and_absent_groups(self):
        compact, light = small_source()
        source, roster = self.work / "small.jgc", self.work / "small.bin"
        source.write_bytes(compact)
        blob = archive(compact, light)
        self.assertEqual(blob[:4], b"JCR2")
        roster.write_bytes(blob)
        rows = self.run_loader(source, roster, "valid", 1, 2, 4, 6, 1 << 50, (1 << 51) - 1)
        self.assertEqual([r["motions"] for r in rows], [1, 1, 1, 2, 1, 51])
        self.run_loader(source, roster, "pressure", 1, 6)
        self.run_loader(source, roster, "reject", 0, 1 << 51)
        # Even files with a valid outer size must reject a bad table reference
        # or a key span that would extend beyond its group.
        entry = struct.unpack_from("<I", blob, 32 + 16)[0]
        motions = struct.unpack_from("<I", blob, entry + 56)[0]
        directory = struct.unpack_from("<I", blob, 28)[0]
        table_groups, key_groups = struct.unpack_from("<II", blob, directory)
        group = directory + 8
        groups = list(struct.iter_unpack("<QII", blob[group:group + (table_groups + key_groups) * 16]))
        model_table = next(at for owners, at, _ in groups[:table_groups] if owners & 2)
        key_offset = 0
        for owners, _, size in groups[table_groups:]:
            if owners & 4 and not owners & 2:
                break
            key_offset += size
        else:
            self.fail("Expected a private rotation sequence for model 2")
        for offset, value, mask in ((entry + motions + 4, 0xffffffff, 2),
                                    (group + 4, 1 << 31, 2),
                                    (model_table, 0xffffffff, 2),
                                    (model_table + 8, 3, 6),          # spills into next selected group
                                    (model_table + 12, key_offset, 2)):  # belongs to unselected model
            corrupt = bytearray(blob)
            struct.pack_into("<I", corrupt, offset, value)
            roster.write_bytes(corrupt)
            self.run_loader(source, roster, "reject", mask)

    @unittest.skipUnless(os.environ.get("JGR_TEST_ASSETS"), "Set JGR_TEST_ASSETS to the prepared game assets")
    def test_all_real_models_and_tutorial_heap(self):
        assets = Path(os.environ["JGR_TEST_ASSETS"])
        source = assets / "chars_compact.jgc"
        candidate = self.work / "shared.bin"
        candidate.write_bytes(archive(source.read_bytes(), (assets / "playerlight.bin").read_bytes()))
        gum = 0x39c05a
        # Test the tutorial alongside masks spanning every model and its LOD.
        masks = [gum] + [((1 << min(6, 51 - i)) - 1) << i for i in range(0, 51, 6)]
        results = self.run_loader(source, candidate, "valid", *masks)
        lesson = results[0]
        self.assertEqual((lesson["motions"], lesson["rows"], lesson["key_spans"]), (1133, 22008, 21406))
        self.assertEqual(lesson["poses"] + lesson["far_poses"], 90000)
        self.assertLess(lesson["bank"], 5284256 - 2 * 1024 * 1024)
        installed = assets / "chars_roster.bin"
        with installed.open("rb") as f:
            magic = f.read(4)
        if magic == b"JCR1":
            baseline, = self.run_loader(source, installed, "valid", gum)
            self.assertEqual(baseline["bank"], 5284256)
            self.assertGreater(baseline["live"] - lesson["live"], 2 * 1024 * 1024)
            print("Tutorial resident heap", baseline["live"], "->", lesson["live"],
                  "bytes, including auxiliary allocations")
        print("Tutorial poses and allocation", lesson)


if __name__ == "__main__":
    unittest.main()
