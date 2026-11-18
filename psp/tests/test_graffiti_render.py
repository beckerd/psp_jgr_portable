"""Transparent paint rejection preserves reveals, materials and draw order."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GraffitiRender(unittest.TestCase):
    def fixture(self, name, use_assets=False, asset_names=None, extra_sources=()):
        with tempfile.TemporaryDirectory(prefix="jgr-paint-") as tmp:
            tmp = Path(tmp)
            stub = (ROOT / "psp/tests/render_stubs/pspgu.h").read_text()
            stub = stub.replace("static unsigned gu_depthoffset;", "static unsigned test_tex_images,test_blend_funcs;\nstatic unsigned gu_depthoffset;")
            stub = stub.replace("{ gu.op=op;", "{ test_blend_funcs++;gu.op=op;")
            stub = stub.replace("{ assert(a>=0 && a<8);", "{ test_tex_images++;assert(a>=0 && a<8);")
            (tmp / "pspgu.h").write_text(stub)
            dead = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
            exe = tmp / "test"
            cmd = ["cc", "-std=c11", "-O1", "-g", "-ffp-contract=off", "-ffunction-sections", "-fdata-sections",
                   "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-DJGR_PORTABLE_ASSETS=1",
                   "-DJGR_DIAGNOSTICS=0", "-I" + str(tmp), "-Ipsp/tests/render_stubs", "-Ipsp/tests/stubs",
                   "-Ipsp/src", "-Ipsp/tests", f"psp/tests/{name}.c", "psp/src/charpose.c", "psp/src/object_graffiti.c",
                   *extra_sources, dead, "-lm", "-o", str(exe)]
            subprocess.run(cmd, cwd=ROOT, check=True)
            assets = os.environ.get("JGR_TEST_ASSETS")
            args = [str(Path(assets) / f"walltags{i}.bin") for i in (1, 2, 3, 5, 6)] if assets and use_assets else []
            if asset_names:
                args = [str(Path(assets) / n) for n in asset_names]
            subprocess.run([str(exe), *args], cwd=ROOT, check=True, timeout=120)


    def test_visibility_and_material_reuse(self):
        self.fixture('graffiti_render', True)

    def test_attached_paint_moving_camera_and_animation_bounds(self):
        self.fixture('graffiti_bounds')

    def test_bubble_binds_selected_art_dimensions(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared game assets')
        self.fixture('spray_bubble_binding',
                     asset_names=['spray_bubble.jsd', 'grf/s00.bin', 'grf/m00.bin', 'grf/l00.bin'],
                     extra_sources=['psp/src/source_data_bubble.c', 'psp/src/source_data_io.c'])

    def test_actual_attached_and_final_templates(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared game assets')
        names = ['objectgraffiti.bin'] + [f'skatergraffiti{i:02d}.bin' for i in range(16)]
        self.fixture('graffiti_special', asset_names=names + ['finalgraffiti.bin'])


if __name__ == "__main__":
    unittest.main()
