import unittest
from psp.tests import test_geometry_probe as helper


class EnemyVehicleDetailTests(unittest.TestCase):
    compile_run = helper.GeometryProbeTests.compile_run

    def test_route_models_and_wreck_effects(self):
        self.compile_run(r'''
#include <assert.h>
#define JGR_PORTABLE_ASSETS 1
#include "gang_view.h"
#include "helidestruct.c"

static const float view[16]={1,0,0,0,0,1,0,0,0,0,-1,0,0,0,0,1};
static const NpcVisibility lens={.far_clip=200,.cone_tan=1,.cone_inverse_cos=1.41421356f,.x_scale=1};
static float select_body(Gang *g,float at,int *mode,const NpcVisibility *camera)
{
    GangViewGate gate=gang_view_gate(g);
    float root[16]={1,0,0,0,0,1,0,0,0,0,1,at-gate.centre[2],0,0,0,1};
    return gang_view_alpha(g,root,view,camera,mode);
}

int main(void)
{
    int mode;
    for(int kind=11;kind<=14;kind++){
        if(kind==13)continue;
        Gang g={.mode=3,.kind=kind};
        assert(select_body(&g,299,&mode,&lens)==1 && mode==1);
        assert(select_body(&g,300,&mode,&lens)==1 && mode==3);
        assert(fabsf(select_body(&g,500,&mode,&lens)-.5f)<1e-5f && mode==3);
        assert(select_body(&g,701,&mode,&lens)==0 && mode==0);
    }
    Gang g={.mode=4,.flags=0x1000000,.wreck={.state=16,.anim=4}};
    unsigned frames[8]={80,80,80,80,80,80,80,80};
    HeliWreckDraw draws[8];
    assert(select_body(&g,450,&mode,&lens)==1 && mode==1);
    assert(heli_wreck_draws(&g.wreck,mode,frames,draws)==3);
    assert(draws[0].part==0 && draws[1].part==2 && draws[2].part==3);
    assert(fabsf(select_body(&g,650,&mode,&lens)-.75f)<1e-5f && mode==3);
    assert(heli_wreck_draws(&g.wreck,mode,frames,draws)==3 && draws[0].part==1);
    g.wreck.state=17;g.wreck.anim=5;g.wreck.frame=22;
    assert(gang_view_gate(&g).centre[0]==-20.f);
    assert(heli_wreck_draws(&g.wreck,mode,frames,draws)==7);
    for(int i=1;i<7;i++)assert(draws[i].part==3+i);
    g.wreck.state=18;
    assert(heli_wreck_draws(&g.wreck,mode,frames,draws)==1 && draws[0].part==1);
    assert(select_body(&g,900,&mode,&lens)==0 && mode==0);
    assert(heli_wreck_draws(&g.wreck,mode,frames,draws)==0);
    g.wreck.flags=0x100;
    assert(heli_wreck_draws(&g.wreck,1,frames,draws)==0);
    NpcVisibility wide=lens;wide.far_clip=160;
    assert(select_body(&g,510,&mode,&wide)<1 && mode==3);
    const float outside[16]={1,0,0,1000,0,1,0,0,0,0,1,300,0,0,0,1};
    assert(gang_view_alpha(&g,outside,view,&lens,&mode)==0 && mode==0);
    return 0;
}
''')
