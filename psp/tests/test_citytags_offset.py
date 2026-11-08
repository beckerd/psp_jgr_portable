"""Bus, bridge, poster and construction paint using the actual Shibuya banks."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class BusPaintOffset(unittest.TestCase):
    def test_actual_geometry_and_reveal(self):
        assets = os.environ.get("JGR_TEST_ASSETS")
        if not assets:
            self.skipTest("Set JGR_TEST_ASSETS to prepared city assets")
        with tempfile.TemporaryDirectory(prefix="jgr-bus-paint-") as tmp:
            exe = Path(tmp) / "test"
            strip = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
            subprocess.run(["cc", "-std=c11", "-O1", "-g", "-ffunction-sections", "-fdata-sections",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-DJGR_PORTABLE_ASSETS=1", "-DJGR_DIAGNOSTICS=0",
                            "-Ipsp/tests/render_stubs", "-Ipsp/tests/stubs", "-Ipsp/src",
                            "psp/tests/citytags_offset.c", "psp/src/charpose.c", "psp/src/object_graffiti.c",
                            strip, "-lm", "-o", str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe), str(Path(assets) / "walltags1.bin"),
                            str(Path(assets) / "stage1.jgs")], check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
