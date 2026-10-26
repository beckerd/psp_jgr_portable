#define JGR_CITY_HUNT 1
#define main legacy_isolation_main
#include "isolation_runtime.c"
#undef main
int main(void)
{
    Level l={.st={.h=(void *)1},.loaded=1};SpikeDetail d=detail(0);
    isolation_button();assert(!isolation_check(&l,&d,1));
    unsigned frames=0;
    while(isolation_run.active) {
        d=detail(frames);l.pl.logic_tick=frames+1;frames++;
        assert(frames<=HUNT_WINDOWS*(ISO_SETTLE+ISO_SAMPLES));
        int result=isolation_check(&l,&d,1);
        if(isolation_run.active)assert(!result && !io_calls);
        else assert(result==2);
    }
    assert(isolation_run.completed && isolation_last_ok && isolation_last_slot==1 && !enabled && !paused);
    assert(city_hunt.nodes[city_hunt.final_node].cut==18 && city_hunt.verified_us[0]==6000 && city_hunt.verified_us[1]==6000);
    isolation_button();assert(!isolation_check(&l,&d,1));d=detail(1);d.frame.eye[0]=3;
    assert(isolation_check(&l,&d,1)==2 && isolation_run.cancelled && !enabled && isolation_last_slot==2);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));isolation_button();
    assert(isolation_check(&l,&d,1)==2 && !enabled && isolation_last_slot==3);
    isolation_button();assert(!isolation_check(&l,&d,1));d.timing.probe_mask=~0u;
    assert(isolation_check(&l,&d,1)==2 && !enabled && isolation_last_slot==4);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));shot_fail=1;
    assert(isolation_check(&l,&d,0)==2 && !enabled && !isolation_last_ok && isolation_last_slot==5);
    assert(resumes==5 && !paused);
    puts("city runtime checks passed: full search, baseline identity, no measurement I/O, movement/cancel/failure recovery");
}
