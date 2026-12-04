"""Focused city/ME probe controls, frame ownership and GPU-independent reporting."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from psp.tests.test_geometry_probe import GeometryProbeTests
from psp.tests.test_savings_probe import FLAGS, STUBS

ROOT = Path(__file__).resolve().parents[2]
FOCUS = FLAGS.replace('#define JGR_CITY_TIMING 1', '#define JGR_CITY_TIMING 0\n#define JGR_GRIND_PROBE 1\n#define JGR_GRIND_FOCUS 1')

class GrindFocusTests(unittest.TestCase):
    compile_run = GeometryProbeTests.compile_run

    def test_direct_mission_patch_applies_to_current_sources(self):
        patch = ROOT / 'tools/portable/patches/grind-square-test.patch'
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for source in ('psp/Makefile', 'psp/src/main.c'):
                target = work / source
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / source, target)
            subprocess.run(['patch', '-s', '-f', '-p1', '-i', str(patch)], cwd=work, check=True)

    def test_capture_sequence_policies_and_restoration(self):
        self.compile_run(FOCUS + '#include "savings_probe.c"\n' + r'''
int pedestrian_me_enabled(void){return 1;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=1};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "focus_fixture";}
int grind_work_pending(unsigned frame,GrindWork *w){(void)frame;memset(w,0,sizeof *w);w->work[0]=2;return 1;}
int main(void){
    assert(SAVINGS_BLOCKS==57 && SAVINGS_TEST_MODES==15);
    assert(!mkdir("data",0700));assert(!mkdir("data/log",0700));
    unsigned expected[]={SAVINGS_NORMAL,SAVINGS_WORLD75,SAVINGS_WORLD50,SAVINGS_CITY_FLAT,
        SAVINGS_CITY_NO_NEAR,SAVINGS_CITY_NO_FAR,SAVINGS_CITY_NO_OPAQUE,SAVINGS_CITY_NO_ALPHA,
        SAVINGS_NO_CITY_SIGNS,SAVINGS_NO_SHADOWS,SAVINGS_NO_GRIND_SIGNS,SAVINGS_HOLD_GRIND_SIGNS,
        SAVINGS_NO_GRIND_LIFTS,SAVINGS_HOLD_LIFTS,SAVINGS_NO_ACTORS};
    float clip[16]={0};FpsProfileScene scene={.zone=3};FpsProfileTotal f={.frames=1,.elapsed_us=50000};f.cpu_us[1]=1000;
    savings_probe_button();
    for(unsigned block=0;block<SAVINGS_BLOCKS;block++){
        unsigned mode=expected[index_at(block)];assert(mode_at(block)==mode);
        for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++){
            savings_probe_scene(++scene.frame,6,1,clip);assert(savings_probe_mode()==mode);
            assert(savings_probe_world_quarters()==(mode==SAVINGS_WORLD75?3:mode==SAVINGS_WORLD50?2:4));
            for(unsigned far=0;far<2;far++)for(unsigned pass=0;pass<2;pass++)
                assert(savings_probe_city_draw(far,pass)== !(mode==SAVINGS_CITY_NO_NEAR && !far || mode==SAVINGS_CITY_NO_FAR && far || mode==SAVINGS_CITY_NO_OPAQUE && !pass || mode==SAVINGS_CITY_NO_ALPHA && pass));
            if(mode==SAVINGS_NO_CITY_SIGNS)assert(savings_probe_hide(SAVINGS_NO_CITY_DRAW) && savings_probe_hide(SAVINGS_NO_GRIND_SIGNS));
            savings_probe_sample(&f,&scene);
        }
        assert(probe.blocks[block].focus.work[0]==48);
    }
    assert(!probe.error && savings_probe_mode()==SAVINGS_NORMAL && savings_probe_world_quarters()==4);
    assert(savings_probe_save());FILE *fout=fopen("data/log/savings_001.txt","rb");assert(fout);
    char line[4096];assert(fgets(line,sizeof line,fout) && strstr(line,"version=3") && strstr(line,"profile=grind_focus"));
    unsigned rows=0;while(fgets(line,sizeof line,fout))if(!strncmp(line,"BLOCK ",6)){assert(strstr(line,"focus_us=") && strstr(line,"focus_work=48,"));rows++;}
    fclose(fout);assert(rows==57);
    savings_probe_button();savings_probe_scene(++scene.frame,6,1,clip);probe.at=3;
    assert(savings_probe_world_quarters()==2);savings_probe_cancel(1);assert(savings_probe_world_quarters()==4);
}
''', [(n,'#pragma once\n'+t) for n,t in STUBS])

    def test_work_owns_submitted_frame_and_excludes_probe(self):
        self.compile_run(FOCUS + '#include "fps_profile.c"\n' + r'''
static unsigned counters[8];
void grind_static_me_totals(unsigned out[8]){memcpy(out,counters,sizeof counters);}
unsigned savings_probe_mode(void){return 0;}
int savings_probe_active(void){return 0;}
int savings_probe_owns_frame(unsigned f){(void)f;return 0;}
void savings_probe_sample(const FpsProfileTotal *f,const FpsProfileScene *s){(void)f;(void)s;}
int main(void){
    for(unsigned i=1;i<=60;i++){
        fps_profile_frame_begin(0);grind_work_add(GRIND_AI,13);counters[0]+=2;counters[5]+=100;
        profile.frame.stage=6;profile.frame.scene.frame=i;profile.frame.scene.zone=5;
        profile.frame.cpu_us[1]=3000;profile.frame.player_us[FPS_PLAYER_CAMERA]=500;
        fps_profile_submit();GrindWork w;assert(grind_work_pending(i,&w) && w.us[GRIND_AI]==13 && w.work[0]==2 && w.work[5]==100);
        fps_profile_frame_begin(0);grind_work_add(GRIND_AI,999);counters[0]+=99;
        assert(grind_work_pending(i,&w) && w.us[GRIND_AI]==13 && w.work[0]==2);
        assert(!grind_work_pending(i+1,&w));grind_work_present(&profile.pending,50000,2000,0,0);
    }
    assert(grind_work_window_count()==1);GrindWorkWindow w;assert(grind_work_window(1,&w));
    assert(w.frames==60 && w.first==1 && w.last==60 && w.detail.us[GRIND_AI]==780 && w.detail.work[0]==120 && w.camera==30000);
    grind_work_present(&profile.pending,50000,2000,0,1);assert(grind_work_window_count()==1 && !grind_work.current_window.frames);
    grind_work_present(&profile.pending,50000,2000,0,0);fps_profile_break();assert(grind_work_window_count()==2);
}
''', [('pspkernel.h', '#pragma once\nstatic unsigned now;static unsigned sceKernelGetSystemTimeLow(void){return ++now;}')])

    def test_8888_viewport_never_borrows_depth_and_restores_hud(self):
        source=(ROOT/'psp/src/world_resolution.inc').read_text()
        ignored='Offset TexSync TexFlush Disable Enable PixelMask TexMode TexImage TexFunc TexFilter TexWrap TexScale TexOffset'.split()
        stubs='\n'.join(f'#define sceGu{x}(...) ((void)0)' for x in ignored)
        self.compile_run(FOCUS + r'''
#include <stdint.h>
#include <string.h>
#define JGR_WORLD_RESOLUTION 4
#define JGR_COLOR_16BIT 0
#define GFX_COLOR_BYTES 4
#define SCR_W 480
#define SCR_H 272
#define BUF_WIDTH 512
static unsigned mode,width,height,right,bottom,copies,submits;
static void *draw_buffer;
static char scratch[4096];
#define sceGeEdramGetAddr() scratch
#define sceGuGetMemory(n) scratch
#define sceGuCopyImage(...) (copies++)
#define ge_submit_aux(...) (submits++)
static void sceGuViewport(int x,int y,unsigned w,unsigned h){(void)x;(void)y;width=w;height=h;}
static void sceGuScissor(int x,int y,unsigned w,unsigned h){(void)x;(void)y;right=w;bottom=h;}
static void gfx_mode2d(void){}static void gfx_mode3d(void){}
''' + stubs + '\n' + source + r'''
unsigned savings_probe_mode(void){return mode;}
int main(void){
    for(unsigned q=2;q<=4;q++){
        gfx_world_resolution(q);mode=SAVINGS_NORMAL;gfx_world_begin(1);assert(width==480 && height==272);
        mode=q==2?SAVINGS_WORLD50:q==3?SAVINGS_WORLD75:SAVINGS_NORMAL;
        gfx_world_begin(1);assert(width==480*q/4 && height==272*q/4 && right==width && bottom==height);
        gfx_world_resolve();gfx_world_resolve();assert(width==480 && height==272 && right==480 && bottom==272);
        assert(!copies && !submits);
        gfx_world_begin(0);assert(width==480 && height==272);gfx_world_resolve();
        mode=SAVINGS_NORMAL;gfx_world_begin(1);assert(world_width==480 && world_height==272);
    }
}
''')

    def test_analysis_recognizes_frame_gain_without_cpu_gain(self):
        from tools.analyze_savings_probe import analyze
        rows=['JGR_SAVINGS version=2 build=synthetic stage=6 profile=grind_components',
              'METHOD blocks=57 samples=24',
              'LAYOUT cpu=22 player=8 player_detail=9 render=25 props=12 city_work=14']
        rows += [f'MODE id={i} name={"hide_city_draw_keep_prep" if i==7 else "mode_"+str(i)} kind=ceiling' for i in range(15)]
        vector=lambda v: ','.join(map(str,v))
        for i in range(57):
            mode=0 if not i%2 else i//2+1 if i//2<14 else 28-i//2
            frame,cpu,ge=(33367,29000,30) if mode==7 else (50000,26000,22000)
            rows.append(f'BLOCK index={i} mode={mode} frames=24 elapsed_us={frame*24} ge_us={ge*24} vblank_us=1000 ticks=24 peds=0 fallbacks=0 city_triangles=100 observer_us=10 eye_drift2=0 clip_drift=0 '
                        f'cpu_us={vector([0,cpu*24]+[0]*20)} player_us={vector([cpu*24]+[0]*7)} player_detail_us={vector([0]*9)} '
                        f'render_us={vector([0]*25)} props_us={vector([0]*12)} city_work={vector([0]*14)} '
                        f'geometry=0,100,0,0,0,0,0 sign_triangles=0 house_frames=0 city_frames=0 city_clock_reads=0 '
                        f'cpu_samples_us={vector([cpu]*24)} elapsed_samples_us={vector([frame]*24)}')
        text='\n'.join(rows)+'\nEND complete=1 error=0 completed_blocks=57\n'
        result=analyze(text)
        row=next(r for r in result['results'] if r['name']=='hide_city_draw_keep_prep')
        self.assertTrue(row['frame_repeatable_signal'])
        self.assertFalse(row['repeatable_signal'])
        text=text.replace('version=2','version=3').replace('profile=grind_components','profile=grind_focus')
        text='\n'.join(line+' focus_us=1,2,3,4,5,6 focus_work=7,8,9,10,11,12,13,14' if line.startswith('BLOCK ') else line for line in text.splitlines())
        result=analyze(text);self.assertEqual(result['profile'],'grind_focus');self.assertAlmostEqual(result['baseline']['ME_queued'],7/24)
        result=analyze(text.replace('profile=grind_focus','profile=grind_hotspots'))
        self.assertEqual(result['profile'],'grind_hotspots');self.assertAlmostEqual(result['baseline']['ME_queued'],7/24)

if __name__=='__main__': unittest.main()
