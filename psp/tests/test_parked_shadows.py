"""Verify the shadow-only adjustment against the actual prepared vehicle bank."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ParkedShadows(unittest.TestCase):
    def test_actual_vehicle_bank(self):
        assets = os.environ.get("JGR_TEST_ASSETS")
        if not assets:
            self.skipTest("Set JGR_TEST_ASSETS to prepared city assets")
        with tempfile.TemporaryDirectory(prefix="jgr-parked-shadows-") as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-std=c11", "-O1", "-g", "-Wall", "-Wextra",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-Ipsp/tests/render_stubs", "-Ipsp/src",
                            "psp/tests/parked_shadows.c", "-lm", "-o", str(exe)],
                           cwd=ROOT, check=True)
            subprocess.run([str(exe), str(Path(assets) / "stage1_obj.jgs")],
                           check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
