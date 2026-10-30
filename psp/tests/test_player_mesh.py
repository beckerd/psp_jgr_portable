"""Ordered topology compiler plus the production renderer's effective triangles."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from psp.tests import test_geometry_probe as helper
ROOT = helper.ROOT

class MeshTests(unittest.TestCase):
    compile_run = helper.GeometryProbeTests.compile_run

    def test_order_winding_capacity_and_restart_parity(self):
        self.compile_run(r'''
#include <assert.h>
#include <string.h>
#include "char_strip.h"
static unsigned rng=13;
static unsigned random_u(void){rng=rng*1664525u+1013904223u;return rng;}
int main(void){
 unsigned short in[1026],out[1026],before[1026];
 for(unsigned trial=0;trial<1200;trial++) {
  unsigned count=6+(random_u()%340)*3;
  for(unsigned i=0;i<count;i+=3) {
   unsigned short tri[3];
   if(i && trial%4 && random_u()%5) {tri[0]=in[i-1];tri[1]=in[i-2];tri[2]=i+17;}
   else {tri[0]=i+11;tri[1]=i+12;tri[2]=i+13;}
   unsigned r=random_u()%3;for(unsigned k=0;k<3;k++)in[i+k]=tri[(r+k)%3];
  }
  memset(out,0xa5,sizeof out);memcpy(before,out,sizeof out);
  unsigned n=char_strip_indices(out,1024,in,count);
  if(!n){assert(!memcmp(out,before,sizeof out));continue;}
  assert(n<count && out[n]==0xa5a5 && out[1024]==0xa5a5);
  unsigned at=0;
  for(unsigned i=2;i<n;i++) {
   unsigned short t[3]={out[i-2],out[i-1],out[i]};
   if(i&1){t[0]=out[i-1];t[1]=out[i-2];}
   if(t[0]==t[1] || t[0]==t[2] || t[1]==t[2])continue;
   assert(at<count && !memcmp(t,in+at,sizeof t));at+=3;
  }
  assert(at==count);
  memcpy(out,before,sizeof out);assert(!char_strip_indices(out,n-1,in,count));assert(!memcmp(out,before,sizeof out));
 }
 memset(out,0xa5,sizeof out);memcpy(before,out,sizeof out);
 in[0]=in[1]=1;assert(!char_strip_indices(out,1024,in,6));
 assert(!char_strip_indices(out,1024,in,1026));assert(!char_strip_indices(out,1024,in,7));
 assert(!memcmp(out,before,sizeof out));
}
''')

    def test_actual_animated_meshes_and_warm_packets(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS for the converted character bank')
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/'mesh'
            command=['cc','-O1','-g','-std=gnu99','-ffp-contract=off','-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections',
                     '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections',
                     '-DJGR_PORTABLE_ASSETS=1','-DJGR_DIAGNOSTICS=0','-Ipsp/src','-Ipsp/tests/stubs',
                     '-Ipsp/tests/render_stubs','-include','psp/tests/host_hud_tables.h',
                     'psp/tests/player_mesh.c','psp/src/charpose.c','psp/src/ped_render_job.c',
                     'psp/src/pedestrian_me.c','-lm','-o',str(exe)]
            built=subprocess.run(command,cwd=ROOT,capture_output=True,text=True)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
            result=subprocess.run([str(exe),str(Path(assets)/'chars.jgc')],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            print(result.stdout,end='')
