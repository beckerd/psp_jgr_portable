from pathlib import Path
import unittest
from psp.tests import test_geometry_probe as helper


class CityPlanCacheTests(unittest.TestCase):
    compile_run = helper.GeometryProbeTests.compile_run

    def test_shared_view_lifetime_span_overflow_and_generation_wrap(self):
        source = Path(__file__).with_name('city_plan_cache.c').read_text()
        self.compile_run(source)

    def test_reused_depth_certificates_match_full_plane_classification(self):
        fixture = Path(__file__).with_name('city_plan_cache.c').read_text()
        prefix = fixture[:fixture.index('static unsigned random_state')]
        plan = (Path(__file__).resolve().parents[1]/'src/stage_city_plan.inc').read_text()
        reference = plan[plan.index('static int __attribute__((noinline)) city_plan_build('):
                         plan.index('static int __attribute__((noinline)) city_plan_repair(')]
        reference = reference.replace('city_plan_build(', 'reference_build(', 1)
        reference = reference.replace(
            'unsigned shared_depth=!memcmp(guard+4,view+4,2*sizeof guard[0]) ? 48u:0u;',
            'unsigned shared_depth=0;')
        self.assertIn('unsigned shared_depth=0;', reference)
        random = fixture[fixture.index('static unsigned random_state'):
                         fixture.index('static void directional_proofs')]
        self.compile_run(prefix + reference + random + r'''
int main(void)
{
    JgsHeader h={.n_batch=1,.n_vert=24,.n_idx=24};
    JgsBatch b={.n_vert=24,.n_idx=24};
    StageBatchBound bound={0,0,0,200};JgsVert v[24]={0};unsigned short ix[24];
    Stage s={.h=&h,.batch=&b,.batch_bounds=&bound,.vert=v,.idx=ix};
    unsigned masks=0,valid=0,distinct=0;
    city_partial_enabled=1;
    for(unsigned trial=0;trial<16000;trial++) {
        bound.cx=random_signed()*20000;bound.cy=random_signed()*2000;bound.cz=random_signed()*20000;
        for(unsigned i=0;i<24;i++) {
            ix[i]=(unsigned short)i;
            v[i].x=bound.cx+random_signed()*100;
            v[i].y=bound.cy+random_signed()*100;
            v[i].z=bound.cz+random_signed()*100;
        }
        float view[6][4]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}},guard[6][4];
        memcpy(guard,view,sizeof guard);unsigned mask=0;
        for(unsigned p=0;p<6;p++) {
            float center=guard[p][0]*bound.cx+guard[p][1]*bound.cy+guard[p][2]*bound.cz;
            float offset=p<4 ? random_signed()*100:((trial&(1u<<(p-4))) ? 15:350);
            view[p][3]=offset-center;
            guard[p][3]=view[p][3]+(p<4 ? 200:0);
            if(center+guard[p][3]<bound.r+1)mask|=1u<<p;
        }
        masks|=1u<<((mask>>4)&3);
        /* A different near/far equation must take the original path. */
        if(trial%5==0){view[5][3]-=40;distinct++;}
        CityPlan expected={0},actual={0};unsigned char codes[24];
        int a=reference_build(&expected,&s,&b,view,guard,42,mask);
        memcpy(codes,city_plan_fresh_codes,sizeof codes);
        int c=city_plan_build(&actual,&s,&b,view,guard,42,mask);
        assert(a==c && !memcmp(codes,city_plan_fresh_codes,sizeof codes));
        if(a){assert(!memcmp(&expected,&actual,sizeof expected));valid++;}
    }
    assert(masks==15 && valid>8000 && distinct==3200);
    return 0;
}
''')
