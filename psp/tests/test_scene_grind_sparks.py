"""Check scripted grind effects against the prepared original EVENTs."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SceneGrindSparks(unittest.TestCase):
    def test_stage_entrances_and_repeat_play(self):
        assets = os.environ.get("JGR_TEST_ASSETS")
        if not assets:
            self.skipTest("Set JGR_TEST_ASSETS to prepared assets")
        with tempfile.TemporaryDirectory() as temp:
            exe = Path(temp) / "scene-grind-sparks"
            sources = ["scene", "source_data_scene_tables", "source_data_io",
                       "source_data_sections", "source_data_scene_command_program"]
            subprocess.run([
                "cc", "-std=gnu99", "-O1", "-ffunction-sections", "-fdata-sections",
                "-DJGR_PORTABLE_ASSETS=1", "-Ipsp/src", "-Ipsp/tests/stubs",
                "-Ipsp/tests/render_stubs", "psp/tests/scene_grind_sparks.c",
                *(f"psp/src/{name}.c" for name in sources),
                "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections",
                "-lm", "-o", str(exe)
            ], cwd=ROOT, check=True)
            subprocess.run([str(exe)], cwd=assets, check=True)


if __name__ == "__main__":
    unittest.main()
