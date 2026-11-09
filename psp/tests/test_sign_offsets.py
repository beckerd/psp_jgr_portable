"""Load-time sign correction: unchanged drawing and exact bank-specific selection."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
STAGES = (1, 2, 3, 5, 6)


class SignOffsets(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        assets = os.environ.get("JGR_TEST_ASSETS")
        if not assets:
            raise unittest.SkipTest("Set JGR_TEST_ASSETS to the five prepared city banks")
        cls.assets = Path(assets)

    def test_calibration(self):
        with tempfile.TemporaryDirectory(prefix="jgr-sign-calibration-") as tmp:
            out, report = Path(tmp) / "data.inc", Path(tmp) / "report.json"
            subprocess.run([sys.executable, "decompile/tools/sign_offset_assets.py",
                            str(self.assets), "--out", str(out), "--report", str(report)],
                           cwd=ROOT, check=True)
            self.assertEqual(out.read_bytes(), (ROOT / "psp/src/stage_sign_offset_data.inc").read_bytes())
            reports = json.loads(report.read_text())
            self.assertEqual([r["stage"] for r in reports], list(STAGES))
            self.assertEqual([len(r["panels"]) for r in reports], [263, 88, 146, 130, 40])
            self.assertEqual(len({r["key"] for r in reports}), 5)
            for r in reports:
                for p in r["panels"]:
                    self.assertTrue(p["sphere_bounds_preserved"]["visibility_group"])
                    self.assertLessEqual(p["ahead_coverage"], .001)
                    self.assertEqual(len(p["triangles"]), 2)
                    self.assertEqual(len(p["vertices"]), 4)
                    if p["name"] == "yellow caution traffic sign":
                        self.assertGreaterEqual(p["rear_coverage_min"], .995)
                    else:
                        self.assertGreaterEqual(p["coverage_min"], p["coverage_required"])
                    if "lod_proof_from" in p:
                        self.assertEqual(p["lod"], 2)
                        self.assertLessEqual(p["lod_position_error"], .001)
            r = reports[0]
            self.assertEqual(r["families"]["pink lettering"], 18)
            self.assertEqual(r["families"]["gair"], 8)
            self.assertEqual(r["families"]["pedestrian button instructions"], 22)
            self.assertEqual(r["families"]["Shibuya station-name panel"], 22)
            self.assertEqual(r["families"]["bridge white poster"], 2)
            self.assertEqual(r["families"]["bridge red display stack"], 20)
            self.assertEqual(hashlib.sha256(json.dumps(r["records"][:241],
                             separators=(",", ":")).encode()).hexdigest(),
                             "fc8ed3d2e24608ea5668fbb3d94d82fc4c04d30c7b94581bb9452b0f08ea93f7")
            posters = r["panels"][241:]
            self.assertEqual({(p["batch"], p["triangles"][0]) for p in posters},
                             {(1661, 0), (4190, 0), (1933, 2)} |
                             {(b, 0) for b in range(1919, 1938)})
            self.assertEqual([p["batch"] for p in posters if p["shared_side_corner"]], [4190])
            for p in posters:
                if p["name"] == "bridge red display stack":
                    self.assertTrue(.022 < p["gap"][0] <= p["gap"][1] < .023)
                    self.assertEqual(p["coverage_mode"], "backed root of rigid display stack")
                else:
                    self.assertTrue(.995 < p["gap"][0] <= p["gap"][1] < .997)
            traffic = [p for p in r["panels"] if p["texture"] == 179]
            expected = {(b, t) for b in (1662, 1663, 4191, 4192)
                        for t in (16, 20, 24, 28, 68, 72, 76, 80, 84, 88, 92)}
            expected.update((b, t) for b in (1664, 4193)
                            for t in (6, 10, 56, 60, 64, 68, 72, 76, 80))
            self.assertEqual({(p["batch"], p["triangles"][0]) for p in traffic}, expected)
            self.assertTrue(all(.016 < p["gap"][0] <= p["gap"][1] < .018 for p in traffic))
            self.assertFalse(any(p["texture"] == 179 for p in r["rejected"]))
            # Preserve the complete PSP-tested set and its storage aliases.
            sys.path.insert(0, str(ROOT / "decompile/tools"))
            from sign_offset_assets import REGIONS
            legacy_names = {x[2] for x in REGIONS}
            # Record field 4 is the alias; field 5 is material flags.
            legacy = [row[:4] + [row[5], r["records"][row[4]-1][:4] +
                      [r["records"][row[4]-1][5]] if row[4] else None]
                      for row, p in zip(r["records"], r["panels"]) if p["name"] in legacy_names]
            self.assertEqual(len(legacy), 176)
            self.assertEqual(hashlib.sha256(json.dumps(legacy, separators=(",", ":")).encode()).hexdigest(),
                             "b4f26d609c5ff1a02f4af30d765fd01617867c9f8a07c5a7a4aa52f78724c712")
            # Every surveyed Bantam and Grind Square traffic front has both
            # LOD versions, even when the far mesh omits the rear geometry.
            for r, count in ((reports[3], 65), (reports[4], 20)):
                self.assertEqual(sum(p["lod"] == 0 for p in r["panels"]), count)
                self.assertEqual(sum(p["lod"] == 2 for p in r["panels"]), count)
            self.assertNotIn("PANIC upper lettering", reports[0]["families"])
            self.assertNotIn("Grind City direction board", reports[3]["families"])

    def test_runtime(self):
        with tempfile.TemporaryDirectory(prefix="jgr-sign-runtime-") as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-std=c11", "-O1", "-g", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-Ipsp/tests/render_stubs",
                            "-Ipsp/src", "psp/tests/sign_offsets.c", "-lm", "-o", str(exe)],
                           cwd=ROOT, check=True)
            for stage in STAGES:
                with self.subTest(stage=stage):
                    bank = self.assets / f"stage{stage}.jgs"
                    subprocess.run([str(exe), str(bank), str(bank.with_suffix(".jvo"))],
                                   check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
