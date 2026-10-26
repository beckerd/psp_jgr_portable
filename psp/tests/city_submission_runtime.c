#define JGR_CITY_SUBMISSION 1
#define main legacy_isolation_main
#include "isolation_runtime.c"
#undef main
int main(void)
{
    Level l={.st={.h=(void *)1},.loaded=1};SpikeDetail d=detail(0);
    const unsigned schedule[]={0,1,0,32,0,0,32,0,1,0};
    assert(ISO_WINDOWS==10 && ISO_SETTLE==8 && ISO_SAMPLES==32);
    isolation_button();assert(!isolation_check(&l,&d,1));
    for(unsigned f=0;f<400;f++) {
        assert(isolation_mask(isolation_run.window)==schedule[f/40]);
        d=detail(f);l.pl.logic_tick=f+1;
        int result=isolation_check(&l,&d,1);
        assert(result==(f==399 ? 2:0));
        if(f<399)assert(!io_calls && !paused && submit_active);
    }
    assert(isolation_run.completed && isolation_last_ok && isolation_last_slot==1 && !enabled && !submit_active);
    for(unsigned i=0;i<10;i++) {
        assert(isolation_windows[i].count==32 && city_submission_windows[i].frames==32);
        assert(city_submission_windows[i].entries==320 && !city_submission_windows[i].changed);
        assert(city_submission_windows[i].batches==(schedule[i]==32 ? 0:320));
        assert(isolation_samples[i][0].frame==i*40+8);
    }
    isolation_button();assert(!isolation_check(&l,&d,1));d=detail(1);d.frame.eye[0]=3;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==2 && !submit_active && !enabled);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));isolation_button();
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==3 && !submit_active);
    isolation_button();assert(!isolation_check(&l,&d,1));d=detail(1);d.timing.probe_mask=99;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==4 && !submit_active);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));submit_sample.valid=0;
    d=detail(1);assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==5 && !submit_active);
    isolation_button();assert(!isolation_check(&l,&d,1));shot_fail=1;
    assert(isolation_check(&l,&d,0)==2 && isolation_last_slot==6 && !isolation_last_ok && !submit_active);
    assert(resumes==6 && !paused && !enabled);
    puts("city submission runtime checks passed: reverse repeats, matched tags, no measurement I/O, bypass proof, cancellation and save failure");
}
