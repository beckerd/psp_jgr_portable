from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]

class ShadowCostTests(unittest.TestCase):
    def test_safe_checkpoint_logging_and_maximum_record_lengths(self):
        with tempfile.TemporaryDirectory(prefix='jgr-shadow-cost-log-') as tmp:
            exe=Path(tmp)/'test'
            subprocess.run(['cc','-std=gnu99','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-DJGR_DIAGNOSTICS=0','-DJGR_FPS_LOGGING=0','-DJGR_FPS_SUMMARY=1','-DJGR_SHADOW_COST=1',
                '-Ipsp/src','psp/tests/fps_summary.c','psp/src/fps_profile.c','-o',str(exe)],
                cwd=ROOT,check=True,capture_output=True,text=True)
            subprocess.run([str(exe)],check=True,capture_output=True,text=True,timeout=30)

    def test_exclusive_phases_cadence_wrap_and_checkpoint_reset(self):
        with tempfile.TemporaryDirectory(prefix='jgr-shadow-cost-') as tmp:
            work=Path(tmp);(work/'pspkernel.h').write_text('unsigned sceKernelGetSystemTimeLow(void);\n')
            exe=work/'test'
            subprocess.run(['cc','-std=gnu99','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all','-DJGR_SHADOW_COST=1',
                '-I'+tmp,'-Ipsp/src','psp/tests/shadow_cost.c','psp/src/shadow_cost.c','-o',str(exe)],
                cwd=ROOT,check=True,capture_output=True,text=True)
            result=subprocess.run([str(exe)],check=True,capture_output=True,text=True,timeout=30)
            self.assertIn('checks passed',result.stdout)

    def test_disabled_collector_has_no_storage_or_clock_dependency(self):
        with tempfile.TemporaryDirectory(prefix='jgr-shadow-cost-') as tmp:
            work=Path(tmp);obj=work/'disabled.o'
            subprocess.run(['cc','-O2','-DJGR_SHADOW_COST=0','-Ipsp/src','-c','psp/src/shadow_cost.c','-o',str(obj)],cwd=ROOT,check=True)
            symbols=subprocess.check_output(['nm',str(obj)],text=True)
            self.assertNotIn('shadow_cost',symbols);self.assertNotIn('sceKernel',symbols)

if __name__=='__main__':unittest.main()
