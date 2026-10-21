"""Load-time sign correction: no replay pass or draw-time geometry mutation."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SignOffsets(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        assets = os.environ.get("JGR_TEST_ASSETS")
        if not assets:
            raise unittest.SkipTest("Set JGR_TEST_ASSETS to the prepared Shibuya bank")
        cls.bank = Path(assets) / "stage1.jgs"

    def test_calibration(self):
        with tempfile.TemporaryDirectory(prefix="jgr-sign-calibration-") as tmp:
            out, report = Path(tmp) / "data.inc", Path(tmp) / "report.json"
            subprocess.run(["python3", "decompile/tools/sign_offset_assets.py",
                            str(self.bank), "--out", str(out), "--report", str(report)],
                           cwd=ROOT, check=True)
            self.assertEqual(out.read_bytes(), (ROOT / "psp/src/stage_sign_offset_data.inc").read_bytes())
            r = json.loads(report.read_text())
            self.assertEqual(r["families"]["pink lettering"], 18)
            self.assertEqual(r["families"]["gair"], 8)
            traffic = [p for p in r["panels"] if p["texture"] == 179]
            expected = {(b, t) for b in (1662, 1663, 4191, 4192)
                        for t in (16, 20, 24, 28, 68, 72, 76, 80, 84, 88, 92)}
            expected.update((b, t) for b in (1664, 4193)
                            for t in (6, 10, 56, 60, 64, 68, 72, 76, 80))
            self.assertEqual({(p["batch"], p["triangles"][0]) for p in traffic}, expected)
            self.assertEqual(len(traffic), 62)
            self.assertEqual(len(r["panels"])-len(traffic), 114)
            self.assertTrue(all(.016 < p["gap"][0] <= p["gap"][1] < .018 for p in traffic))
            self.assertTrue(all(.266 < p["separation_after"][0] <= p["separation_after"][1] < .268 for p in traffic))
            self.assertTrue(all(p["alias_batches"] for p in traffic))
            self.assertFalse(any(p["texture"] == 179 for p in r["rejected"]))
            self.assertTrue(all(all(p["sphere_bounds_preserved"].values()) for p in r["panels"]))
            diamonds = [p for p in traffic if p["name"] == "yellow caution traffic sign"]
            self.assertEqual(len(diamonds), 6)
            self.assertTrue(all(p["coverage_mode"] == "diamond rear within cutout front" and
                                .48 <= p["coverage_min"] <= .50 and p["rear_coverage_min"] >= .995
                                for p in diamonds))
            self.assertTrue(all(p["coverage_min"] >= .995 for p in r["panels"] if p not in diamonds))
            self.assertTrue(all(p["ahead_coverage"] <= .001 for p in r["panels"]))

    def test_runtime(self):
        with tempfile.TemporaryDirectory(prefix="jgr-sign-runtime-") as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-std=c11", "-O1", "-g", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-Ipsp/tests/render_stubs",
                            "-Ipsp/src", "psp/tests/sign_offsets.c", "-lm", "-o", str(exe)],
                           cwd=ROOT, check=True)
            subprocess.run([str(exe), str(self.bank), str(self.bank.with_suffix(".jvo"))],
                           check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
