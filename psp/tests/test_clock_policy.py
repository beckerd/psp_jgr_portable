"""Default clocks must preserve firmware selections and report setter failures."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DRIVER = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "clock_policy.h"
static int cpu,bus,calls,result,ignore;
int scePowerGetCpuClockFrequencyInt(void){return cpu;}
int scePowerGetBusClockFrequencyInt(void){return bus;}
int scePowerSetClockFrequency(int pll,int c,int b){
 assert(pll==333 && c==333 && b==166);calls++;
 if(!result && !ignore){cpu=c;bus=b;}return result;
}
int main(void){
 const int cases[][3]={{222,111,1},{266,133,1},{332,166,1},{333,166,0},
  {403,201,0},{443,166,0},{333,133,0},{222,201,0},{0,166,0},{-1,166,0},
  {222,0,0},{222,-1,0},{1000,500,0}};
 for(unsigned i=0;i<sizeof cases/sizeof *cases;i++){
  cpu=cases[i][0];bus=cases[i][1];calls=0;
  JgrClockResult r=jgr_clock_apply_defaults();
  assert(r.cpu_before==cases[i][0] && r.bus_before==cases[i][1]);
  assert(r.applied==cases[i][2] && calls==cases[i][2] && !r.result);
  assert(r.cpu_after==(r.applied?333:r.cpu_before));
  assert(r.bus_after==(r.applied?166:r.bus_before));
  assert(!jgr_clock_apply_defaults().applied); /* repeated startup/resume */
 }
 cpu=222;bus=111;calls=0;result=-7;
 JgrClockResult r=jgr_clock_apply_defaults();
 assert(calls==1 && r.applied && r.result==-7 && cpu==222 && bus==111);
 result=0;ignore=1;calls=0;r=jgr_clock_apply_defaults();
 assert(calls==1 && r.applied && !r.result && r.cpu_after==222 && r.bus_after==111);
 /* ARK may report 333 despite a faster physical PLL. Do not touch it. */
 cpu=333;bus=166;calls=0;r=jgr_clock_apply_defaults();assert(!calls && !r.applied);
 char line[256];snprintf(line,sizeof line,JGR_CLOCK_LOG_FORMAT,JGR_CLOCK_LOG_ARGS("startup",r));
 assert(strstr(line,"source=scePower cpu_mhz=333 bus_mhz=166"));
 assert(strstr(line,"applied_defaults=0 result=0\n"));
 return 0;
}
'''


class ClockPolicy(unittest.TestCase):
    def test_defaults_overclock_unknown_and_firmware_override(self):
        with tempfile.TemporaryDirectory(prefix='jgr-clocks-') as tmp:
            d = Path(tmp)
            (d/'psppower.h').write_text('int scePowerGetCpuClockFrequencyInt(void);\n'
                                      'int scePowerGetBusClockFrequencyInt(void);\n'
                                      'int scePowerSetClockFrequency(int,int,int);\n')
            (d/'test.c').write_text(DRIVER)
            subprocess.run(['cc', '-std=c99', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                            '-fsanitize=address,undefined', '-I'+tmp, '-I'+str(ROOT/'psp/src'),
                            str(d/'test.c'), '-o', str(d/'test')], check=True)
            subprocess.run([str(d/'test')], check=True)


if __name__ == '__main__':
    unittest.main()
