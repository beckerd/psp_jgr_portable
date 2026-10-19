"""Production street-prop behavior with synthetic geometry and pose inputs."""
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
class StreetSignRuntime(unittest.TestCase):
    def test_lifecycle_and_idle_cost(self):
        with tempfile.TemporaryDirectory(prefix='jgr-sign-runtime-') as tmp:
            folder=Path(tmp)
            source=(ROOT/'psp/src/street_props.c').read_text()
            self.assertEqual(source.count('#include "source_data_ptr_street_props_data.inc"'),1)
            (folder/'street_props_test.c').write_text(source.replace('#include "source_data_ptr_street_props_data.inc"','#include "street_sign_fixture.inc"'))
            exe=folder/'test'
            subprocess.run(['cc','-std=c11','-O1','-g','-ffp-contract=off','-fsanitize=address,undefined','-fno-sanitize-recover=all','-DJGR_PORTABLE_ASSETS=1','-DJGR_DIAGNOSTICS=0','-Ipsp/tests/stubs','-Ipsp/tests','-Ipsp/src','-I'+tmp,'psp/tests/street_sign_runtime.c','-lm','-o',str(exe)],cwd=ROOT,check=True)
            run=subprocess.run([str(exe)],capture_output=True,text=True,timeout=20)
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
if __name__=='__main__':unittest.main()
