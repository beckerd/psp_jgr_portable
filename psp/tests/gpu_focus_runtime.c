#define JGR_GPU_FOCUS 1
#define JGR_CITY_SUBMISSION 1
#define main legacy_isolation_main
#include "isolation_runtime.c"
#undef main
int main(void)
{
    Level l={.st={.h=(void *)1},.loaded=1};SpikeDetail d=detail(0);
    const unsigned targets[]={32768,256,1,4,2,16,8,512,1024,2048,4096,8192,16384,31};
    assert(ISO_WINDOWS==58 && ISO_SETTLE==6 && ISO_SAMPLES==24);
    isolation_button();assert(!isolation_check(&l,&d,1));
    for(unsigned f=0;f<1740;f++) {
        unsigned w=f/30,at=w%29,expected=at&1 ? targets[w<29 ? (at-1)/2:13-(at-1)/2]:0;
        assert(isolation_mask(isolation_run.window)==expected && submit_sample.mode==expected);
        d=detail(f);l.pl.logic_tick=f+1;
        assert(isolation_check(&l,&d,1)==(f==1739 ? 2:0));
        if(f<1739)assert(!io_calls && !paused && submit_active);
    }
    assert(isolation_run.completed && isolation_last_ok && !enabled && !submit_active);
    for(unsigned w=0;w<58;w++) {
        assert(isolation_windows[w].count==24 && city_submission_windows[w].batches==240);
        assert(gpu_focus_windows[w].frames==24 && gpu_focus_windows[w].calls[2]==0);
        assert(gpu_focus_windows[w].disabled==(isolation_mask(w)==256 ? 144:0));
    }
    isolation_button();assert(!isolation_check(&l,&d,1));d=detail(1);d.frame.eye[0]=3;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==2 && !submit_active && !enabled);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));isolation_button();
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==3 && !submit_active);
    isolation_button();assert(!isolation_check(&l,&d,1));d=detail(1);d.timing.probe_mask=99;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==4 && !submit_active);
    d=detail(1);isolation_button();assert(!isolation_check(&l,&d,1));submit_sample.texture_disabled=1;d=detail(1);
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==5 && !submit_active);
    isolation_button();assert(!isolation_check(&l,&d,1));shot_fail=1;
    assert(isolation_check(&l,&d,0)==2 && isolation_last_slot==6 && !isolation_last_ok && !submit_active);
    assert(resumes==6 && !paused && !enabled);
    puts("GPU focus runtime checks passed: one sweep, 14 targets with reverse repeats, geometry proof, no measurement I/O, cancellation and save failures");
}
