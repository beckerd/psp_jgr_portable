#define JGR_CITY_HYPOTHESES 1
#define JGR_CITY_SUBMISSION 1
#define main legacy_isolation_main
#include "isolation_runtime.c"
#undef main
int main(void)
{
    Level l={.st={.h=(void *)1},.loaded=1};SpikeDetail d=detail(0);
    const unsigned schedule[]={0,64,0,128,0,0,128,0,64,0};
    isolation_button();assert(!isolation_check(&l,&d,1));
    for(unsigned f=0;f<400;f++) {
        assert(isolation_mask(isolation_run.window)==schedule[f/40] && profile_mode==schedule[f/40]);
        assert(!(isolation_mask(isolation_run.window)&ISO_ALL));
        d=detail(f);l.pl.logic_tick=f+1;
        assert(isolation_check(&l,&d,1)==(f==399 ? 2:0));
        if(f<399)assert(!io_calls && !paused && submit_active);
    }
    assert(isolation_run.completed && isolation_last_ok && !profile_mode && !enabled && !submit_active);
    for(unsigned i=0;i<10;i++) {
        assert(isolation_windows[i].count==32 && city_submission_windows[i].batches==320);
        assert(city_hypothesis_windows[i].enabled_frames==(schedule[i] ? 32:0));
        assert(city_hypothesis_windows[i].work[CITY_HYP_draw_calls]==8*32);
        assert(city_hypothesis_windows[i].phase[CITY_GEOMETRY]==(schedule[i]==64 ? 3000*32:0));
        assert(city_hypothesis_windows[i].phase[CITY_SUBMISSION]==(schedule[i]==128 ? 1200*32:0));
    }
    isolation_button();assert(!isolation_check(&l,&d,1));
    /* Cancel after reaching an enabled timing window. */
    for(unsigned f=0;f<45;f++){d=detail(f);l.pl.logic_tick=f+1;assert(!isolation_check(&l,&d,1));}
    assert(profile_mode==64);d=detail(45);d.frame.eye[0]=3;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==2 && !profile_mode && !submit_active && !enabled);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));isolation_button();
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==3 && !profile_mode);
    isolation_button();assert(!isolation_check(&l,&d,1));d=detail(1);d.timing.probe_mask=99;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==4 && !profile_mode);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));d=detail(1);d.city.timing.enabled=1;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==5 && !profile_mode);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));shot_fail=1;
    assert(isolation_check(&l,&d,0)==2 && isolation_last_slot==6 && !isolation_last_ok && !profile_mode);
    assert(resumes==6 && !paused && !enabled);
    puts("city hypothesis runtime checks passed: selective scopes, unchanged workload, timers-off baselines, no measurement I/O, cancellation and failures");
}
