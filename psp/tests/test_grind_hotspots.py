"""Sample ownership and targeted removals, without changing live simulation."""
import os
import unittest
from psp.tests import test_geometry_probe as geometry
from psp.tests.test_grind_focus import FOCUS
from psp.tests.test_savings_probe import STUBS
from psp.tests import test_render_batching as rendering

FLAGS = FOCUS + '#define JGR_GRIND_HOTSPOTS 1\n'

class GrindHotspotsTests(unittest.TestCase):
    compile_run = geometry.GeometryProbeTests.compile_run
    fixture = rendering.RenderBatchingTests.fixture

    def test_sample_gating_nesting_overflow_and_submitted_ownership(self):
        self.compile_run(FLAGS + '#include "fps_profile.c"\n' + r'''
void grind_static_me_totals(unsigned out[8]){memset(out,0,32);}
unsigned savings_probe_mode(void){return 0;}
int savings_probe_active(void){return 0;}
int savings_probe_owns_frame(unsigned f){(void)f;return 0;}
void savings_probe_sample(const FpsProfileTotal *f,const FpsProfileScene *s){(void)f;(void)s;}
int main(void){
    for(unsigned frame=0;frame<16;frame++) {
        grind_work_begin();unsigned start=now;
        {GANG_COST_SCOPE(outside,GANG_COST_FLOOR);}
        assert(now==start);
        {
            GANG_COST_ROOT(root,3,0,4);
            {GANG_COST_SCOPE(nav,GANG_COST_NAV);{GANG_COST_SCOPE(nested,GANG_COST_NAV);}}
            {GANG_COST_SCOPE(floor,GANG_COST_FLOOR);}
        }
        GangCost *g=&grind_work.current.gang;
        if(frame%8)assert(now==start && !g->frames && !g->calls[0]);
        else {
            assert(g->frames==1 && now-start==6 && g->us[0]==5);
            assert(g->us[GANG_COST_NAV]==1 && g->us[GANG_COST_FLOOR]==1);
            assert(g->calls[GANG_COST_NAV]==1 && g->family[0].members==4);
            assert(!grind_work.gang_active && !grind_work.gang_depth[GANG_COST_NAV]);
            grind_work_submit(frame);GrindWork out;assert(grind_work_pending(frame,&out));
            memset(g,0,sizeof *g);assert(grind_work_pending(frame,&out) && out.gang.us[0]==5);
        }
    }
    memset(&grind_work.current.gang,0,sizeof(GangCost));grind_work.current.gang.frames=1;
    for(unsigned kind=0;kind<12;kind++){GANG_COST_ROOT(root,kind,2,1);}
    GangCost merged={0};gang_cost_merge(&merged,&grind_work.current.gang);
    gang_cost_merge(&merged,&grind_work.current.gang);
    assert(merged.frames==2 && merged.calls[0]==24);
    assert(merged.family[7].key==~0u && merged.family[7].calls==10);
    for(unsigned i=0;i<7;i++)assert(merged.family[i].key==(i<<8|2) && merged.family[i].calls==2);
}
''', [('pspkernel.h', '#pragma once\nstatic unsigned now;static unsigned sceKernelGetSystemTimeLow(void){return ++now;}')])

    def test_group_sequence_matching_and_restoration(self):
        self.compile_run(FLAGS + '#include "savings_probe.c"\n' + r'''
int pedestrian_me_enabled(void){return 1;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=1};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "hotspots_fixture";}
int grind_work_pending(unsigned frame,GrindWork *w){(void)frame;memset(w,0,sizeof *w);return 1;}
int main(void){
    assert(SAVINGS_BLOCKS==57 && SAVINGS_TEST_MODES==15);
    unsigned expected[]={SAVINGS_NORMAL,SAVINGS_NO_GRIND_SIGNS,SAVINGS_CITY_NO_FAR,
        SAVINGS_SIGN24,SAVINGS_SIGN27,SAVINGS_SIGN23,SAVINGS_SIGN16,SAVINGS_SIGN20,SAVINGS_SIGN21,
        SAVINGS_FAR_BACKING,SAVINGS_FAR_WINDOW34,SAVINGS_FAR_WINDOW25,SAVINGS_FAR_WALL70,SAVINGS_FAR_DOOR90,SAVINGS_FAR_SHOPS64};
    unsigned types[]={24,27,23,16,20,21};
    float clip[16]={0};FpsProfileScene scene={.zone=3};FpsProfileTotal f={.frames=1,.elapsed_us=50000};f.cpu_us[1]=1000;
    savings_probe_button();
    for(unsigned b=0;b<SAVINGS_BLOCKS;b++) {
        unsigned m=expected[index_at(b)];assert(mode_at(b)==m);
        for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++) {
            savings_probe_scene(++scene.frame,6,1,clip);
            for(unsigned t=0;t<40;t++)assert(savings_probe_sign_draw(t)==!(m>=SAVINGS_SIGN24 && m<=SAVINGS_SIGN21 && t==types[m-SAVINGS_SIGN24]));
            for(int t=-1;t<140;t++) {
                assert(savings_probe_far_texture(0,t));
                int hide=(m==SAVINGS_FAR_BACKING && t>=130 && t<=132) || (m==SAVINGS_FAR_WINDOW34 && t==34) ||
                    (m==SAVINGS_FAR_WINDOW25 && t==25) || (m==SAVINGS_FAR_WALL70 && t==70) ||
                    (m==SAVINGS_FAR_DOOR90 && t==90) || (m==SAVINGS_FAR_SHOPS64 && t==64);
                assert(savings_probe_far_texture(1,t)==!hide);
            }
            savings_probe_sample(&f,&scene);
        }
    }
    assert(!probe.error && savings_probe_mode()==SAVINGS_NORMAL);
    assert(!mkdir("data",0700) && !mkdir("data/log",0700) && savings_probe_save());
    FILE *in=fopen("data/log/savings_001.txt","r");assert(in);char line[4096];assert(fgets(line,sizeof line,in) && strstr(line,"profile=grind_hotspots"));fclose(in);
    savings_probe_button();savings_probe_scene(++scene.frame,6,1,clip);probe.at=5;
    assert(!savings_probe_sign_draw(24));savings_probe_cancel(1);assert(savings_probe_sign_draw(24));
}
''', [(n,'#pragma once\n'+t) for n,t in STUBS])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'prepared assets required')
    def test_actual_sign_groups_preserve_shared_clocks(self):
        self.fixture('grind_components', ['grind_signs.jgc','grind_signs.bin','grind_lifts.jgc'],
            sources=['psp/src/charpose.c','psp/src/ped_render_job.c'],
            defines=['-DJGR_SAVINGS_PROBE=1','-DJGR_GRIND_PROBE=1','-DJGR_GRIND_FOCUS=1','-DJGR_GRIND_HOTSPOTS=1','-DJGR_FPS_LOGGING=1','-DJGR_DIAGNOSTICS=0'])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_CITY_VIEWS'), 'prepared assets and camera required')
    def test_far_groups_preserve_batching_triangle_stream(self):
        self.fixture('stage_far_batch', ['stage6.jgs',os.environ['JGR_TEST_CITY_VIEWS']],
            defines=['-DJGR_GRIND_FOCUS=1','-DJGR_GRIND_HOTSPOTS=1'])

if __name__=='__main__': unittest.main()
