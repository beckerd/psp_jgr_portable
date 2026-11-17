"""Exact query-invariant hoist versus the frozen infinite-edge broadphase."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class CollisionBodyBoundsTests(unittest.TestCase):
    def test_original_infinite_edges_and_ordered_contacts(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared city collision banks')
        source = (ROOT/'psp/src/collide.c').read_text()
        source = source.replace('static int body_outside(', 'static int body_outside_candidate(', 1)
        marker = 'typedef struct {int stationary,moving;} BodySweep;'
        self.assertIn(marker, source)
        reference = (ROOT/'psp/tests/collision_body_bounds_reference.inc').read_text()
        dispatch = '''
static int test_reference;
static int body_outside(const ColTri *t,const float *lo,const float *hi,const BodyBounds *bounds)
{return test_reference ? body_outside_reference(t,lo,hi):body_outside_candidate(t,lo,hi,bounds);}
'''
        source = source.replace(marker, reference+dispatch+marker, 1)
        source = '#include <assert.h>\n#include <stdio.h>\n'+source
        source += (ROOT/'psp/tests/collision_body_bounds.c').read_text()
        with tempfile.TemporaryDirectory(prefix='jgr-body-bounds-') as tmp:
            path=Path(tmp)/'probe.c';path.write_text(source);exe=Path(tmp)/'probe'
            cmd=['cc','-std=gnu99','-O1','-g','-ffp-contract=off',
                 '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                 '-ffunction-sections','-fdata-sections','-DJGR_PORTABLE_ASSETS=1',
                 '-DJGR_DIAGNOSTICS=0','-Ipsp/src','-Ipsp/tests/render_stubs','-Ipsp/tests/stubs',
                 '-include','psp/tests/host_hud_tables.h',
                 '-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)',str(path),
                 '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)]
            build=subprocess.run(cmd,cwd=ROOT,capture_output=True,text=True)
            self.assertEqual(build.returncode,0,build.stdout+build.stderr)
            run=subprocess.run([str(exe),str(Path(assets).resolve())],cwd=ROOT,capture_output=True,text=True,timeout=180)
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
            self.assertIn('checks passed',run.stdout);print(run.stdout,end='')


if __name__=='__main__':
    unittest.main()
