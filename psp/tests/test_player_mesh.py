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

    def test_order_winding_capacity_and_no_connectors(self):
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
  assert(n==count/3+2 && n<count && out[n]==0xa5a5 && out[1024]==0xa5a5);
  unsigned at=0;
  for(unsigned i=2;i<n;i++) {
   unsigned short t[3]={out[i-2],out[i-1],out[i]};
   if(i&1){t[0]=out[i-1];t[1]=out[i-2];}
   assert(t[0]!=t[1] && t[0]!=t[2] && t[1]!=t[2]);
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

    def test_recorded_rival_body_lod_and_skins(self):
        self.compile_run(r'''
#include <assert.h>
#include "npc_visibility.h"
int main(void){
 const float depths[]={-24,0,500,501,749,750,875,999,1000,1001};
 const float alpha[]={1,1,1,1,1,1,.5f,.004f,0,0};
 for(unsigned i=0;i<sizeof depths/sizeof *depths;i++){
     float depth=depths[i];
     assert(chase_rival_opacity(0,0,depth,1,25)==alpha[i]);
     assert(rival_body_row(1,depth,0)==0 && rival_body_row(1,depth,1)==0);
     assert(rival_body_row(0,depth,0)==(depth>500?0:-1));
     assert(rival_body_row(0,depth,1)==(depth>500?1:2));
 }
 assert(chase_rival_opacity(0,0,-26,1,25)==0);
 assert(chase_rival_opacity(126,0,100,1,25)==0 && chase_rival_opacity(125,0,100,1,25)==1);
 for(unsigned i=0;i<3;i++){
     assert(rival_body_skin(i,3)==(int)i);
     assert(rival_body_skin(i,4)==(int)i+(i!=0));
 }
}
''')

    def test_recorded_rival_widescreen_edges(self):
        main = (ROOT/'psp/src/main.c').read_text()
        begin = main.index('static float rival_view_opacity(')
        function = main[begin:main.index('\n}', begin) + 2]
        self.compile_run(r'''
#include <assert.h>
#include "npc_visibility.h"
typedef struct {float x,y,z;} Player;
''' + function + r'''
int main(void){
    const float view[16]={1,0,0,0,0,1,0,0,0,0,-1,0,0,0,0,1};
    const float aspects[]={4.f/3.f,480.f/272.f};
    const float focal=417.08728f;
    for(unsigned i=0;i<2;i++){
        NpcVisibility lens={.cone_tan=.9998082f,.cone_inverse_cos=1.414078f};
        npc_visibility_aspect(&lens,aspects[i]);
        float depth,padding=25.f/lens.cone_inverse_cos;
        for(int sx=-1;sx<=1;sx+=2)for(int sy=-1;sy<=1;sy+=2){
            Player p={480.f*sx,250.f*sy,500.f};
            float x_ndc=p.x*focal/(240.f*aspects[i]*p.z);
            assert((fabsf(x_ndc)<1.f)==(i==1) && fabsf(p.y)*focal<240.f*p.z);
            assert(rival_view_opacity(&p,view,&lens,padding,&depth)==(i==1 ? 1.f:0.f));
            assert(depth==500.f && rival_body_row(0,depth,0)==-1);
        }
        Player above={0,550,500},fading={0,0,875},hidden={0,0,1000};
        assert(rival_view_opacity(&above,view,&lens,padding,&depth)==0);
        assert(rival_view_opacity(&fading,view,&lens,padding,&depth)==.5f && depth==875.f);
        assert(rival_view_opacity(&hidden,view,&lens,padding,&depth)==0);
    }
}
''')

    def test_solo_rival_waiting_running_and_fade(self):
        self.compile_run(r'''
#include <assert.h>
#define JGR_PORTABLE_ASSETS 1
#include "gang_view.h"
int main(void){
 JgcHeader h={.n_chars=68};JgcChar models[68]={0};unsigned lod[51]={0};
 Chars roster={.h=&h,.chars=models,.source_lod=lod,.source_lod_count=51},waiting[3]={0};
 for(int row=0;row<4;row++)models[row].nbones=20;
 for(int f=0;f<3;f++){waiting[f].h=&h;waiting[f].chars=models;lod[42+f]=65+f;models[65+f].nbones=20;}
 const float d[]={99,100,249,250,325,400,401},opacity[]={1,1,1,1,.5f,0,0};
 const int modes[]={1,2,2,3,3,3,0};
 float root[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
 float view[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
 for(int f=0;f<3;f++)for(int skin=0;skin<3;skin++)for(int i=0;i<7;i++){
    Gang g={.mode=1,.kind=18+f,.state=5,.solo_skin=skin};int mode,model=42+f;
    NpcVisibility lens={.far_clip=200,.cone_tan=1,.cone_inverse_cos=1,.x_scale=1};
    root[11]=-d[i];float alpha=gang_view_alpha(&g,root,view,&lens,&mode);
    assert(mode==modes[i] && alpha==opacity[i]);if(!alpha)continue;
    assert(gang_render_model(&roster,waiting,&g,mode,&model)==waiting+f && model==(mode==1 ? skin:3));
    g.solo_departed=1;model=42+f;
    assert(gang_render_model(&roster,waiting,&g,mode,&model)==&roster && model==(mode==1 ? 42+f:65+f));
 }
}
''')

    def test_ground_enemy_source_bounds_and_distance_classes(self):
        self.compile_run(r'''
#include <assert.h>
#include <math.h>
#define JGR_PORTABLE_ASSETS 1
#include "gang_view.h"
int main(void){
    const struct {int kind,owner;float near,fade,far;} cases[]={
        {0,0,100,300,600},{5,0,100,300,600},{23,0,100,300,600},
        {6,0,200,400,700},{7,0,100,400,700},{17,2,100,300,600},
        {21,9,100,300,600},{22,6,400,400,500},
    };
    NpcVisibility lens={.cone_tan=1,.cone_inverse_cos=1,.x_scale=1};
    float root[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float view[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for(unsigned i=0;i<sizeof cases/sizeof *cases;i++){
        Gang g={.kind=cases[i].kind,.mode=cases[i].owner};
        GangViewGate gate=gang_view_gate(&g);
        const float distance[]={cases[i].near-1,cases[i].near,(cases[i].fade+cases[i].far)*.5f,cases[i].far,cases[i].far+1};
        const int modes[]={1,cases[i].near==cases[i].fade ? 3:2,3,3,0};
        const float alpha[]={1,1,.5f,0,0};
        root[3]=0;
        for(int j=0;j<5;j++){
            root[11]=-distance[j]-gate.centre[2];
            int mode;
            assert(fabsf(gang_view_alpha(&g,root,view,&lens,&mode)-alpha[j])<.0001f);
            assert(mode==modes[j]);
        }
        root[11]=-50;root[3]=100;
        int mode;assert(gang_view_alpha(&g,root,view,&lens,&mode)==0 && mode==0);
    }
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
            bank = Path(assets)
            subprocess.run([exe,'--running-rivals',bank/'chars_compact.jgc',bank/'chars_roster.bin',
                            bank/'playerlight.bin'],check=True)
            args = [str(exe), bank/'chars.jgc', bank/'playerlight.bin']
            for model in range(16):
                args.extend([bank/f'spraychar{model:02}.jgc', bank/f'spraychar{model:02}.bin'])
            result=subprocess.run(args,capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            dedicated=[*sorted(bank.glob('*_chase.jgc')),*sorted(bank.glob('race*.jgc')),bank/'garage_pending.jgc',*sorted(bank.glob('rival_wait*.jgc')),
                       *sorted(bank.glob('eventplay*.jgc')),
                       *sorted(bank.glob('recruitmouth*.jgc'))]
            inline=subprocess.run([str(exe),'--inline',bank/'chars.jgc',*dedicated],capture_output=True,text=True)
            self.assertEqual(inline.returncode,0,inline.stdout+inline.stderr)
            print(inline.stdout,end='')
            print(result.stdout,end='')
