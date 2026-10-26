#define JGR_RIVAL_TEST 1
#define JGR_CITY_SUBMISSION 1
#define main legacy_isolation_main
#include "isolation_runtime.c"
#undef main
#include "../src/rival_probe.c"
static SpikeDetail rival_detail(unsigned f)
{
    SpikeDetail d=detail(f);unsigned mode=isolation_mask(isolation_run.window);
    d.rivals=(RivalProbeFrame){.mode=mode,.count=1};
    d.rivals.actor[0]=(RivalProbeActor){.slot=3,.kind=18,.model=23,.handled=1,
        .words=300,.batches=20,.vertices=1519,.triangles=1500,.calls=1,.blocked_calls=!!mode};
    d.timing.gpu_finish_us-=mode ? 4000:0;d.timing.vblank_us+=mode ? 4000:0;
    return d;
}
int main(void)
{
    Level l={.st={.h=(void *)1},.loaded=1};SpikeDetail d=detail(0);
    assert(ISO_WINDOWS==6 && ISO_SETTLE==8 && ISO_SAMPLES==32);
    isolation_button();assert(!isolation_check(&l,&d,1));
    for(unsigned f=0;f<240;f++) {
        d=rival_detail(f);l.pl.logic_tick=f+1;
        assert(isolation_check(&l,&d,1)==(f==239 ? 2:0));
        if(f<239)assert(!io_calls && !paused && submit_active);
    }
    assert(isolation_run.completed && isolation_last_ok && !enabled && !submit_active && !selected);
    isolation_button();assert(!isolation_check(&l,&d,1));d=rival_detail(1);d.frame.eye[0]=3;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==2 && !selected);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));isolation_button();
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==3 && !selected);
    isolation_button();assert(!isolation_check(&l,&d,1));d=rival_detail(1);d.timing.probe_mask=99;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==4 && !selected);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));d=rival_detail(1);d.rivals.overflow=1;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==5 && !selected);
    isolation_button();assert(!isolation_check(&l,&d,1));shot_fail=1;
    assert(isolation_check(&l,&d,0)==2 && isolation_last_slot==6 && !isolation_last_ok && !selected);
    assert(resumes==6 && !paused && !enabled);
    puts("rival runtime checks passed: repeated matched windows, packet proof, no measurement I/O, camera/cancel/failure restoration");
}
