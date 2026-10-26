#define JGR_TRAFFIC_TEST 1
#define main legacy_isolation_main
#include "isolation_runtime.c"
#undef main
static SpikeDetail traffic_detail(unsigned f)
{
    SpikeDetail d=detail(f);unsigned mode=isolation_mask(isolation_run.window),off=mode==ISO_TRAFFIC_BYPASS;
    d.traffic_probe=(TrafficDrawProbe){.mode=mode,.calls=1,.skipped=off,.world_tick=f+100,.active=18,.submitted_calls=off ? 0:12};
    if(!off)d.traffic_draw=(TrafficDrawProfile){.frames=1,.candidates=18,.source_rejected=4,.frustum_rejected=1,
        .drawn=3,.far_drawn=3,.posed_bones=4,.triangles=101,.us=1400,.sample_prepares=4,.state_batches=1,.distance_rejected=10};
    d.timing.gpu_finish_us-=off ? 2000:0;d.timing.vblank_us+=off ? 2000:0;
    return d;
}
int main(void)
{
    Level l={.loaded=1};SpikeDetail d=detail(0);
    assert(ISO_WINDOWS==6 && ISO_SETTLE==8 && ISO_SAMPLES==32);
    isolation_button();assert(!isolation_check(&l,&d,1));
    for(unsigned f=0;f<240;f++) {
        d=traffic_detail(f);l.pl.logic_tick=f+1;
        assert(isolation_check(&l,&d,1)==(f==239 ? 2:0));
        if(f<239)assert(!io_calls && !paused && enabled);
    }
    assert(isolation_run.completed && isolation_last_ok && !enabled && !traffic_selected);
    d=detail(0);isolation_button();assert(!isolation_check(&l,&d,1));d=traffic_detail(1);d.frame.eye[0]=3;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==2 && !traffic_selected);
    d=detail(0);isolation_button();assert(!isolation_check(&l,&d,1));isolation_button();
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==3 && !traffic_selected);
    d=detail(0);isolation_button();assert(!isolation_check(&l,&d,1));d=traffic_detail(1);d.timing.probe_mask=99;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==4 && !traffic_selected);
    d=detail(0);isolation_button();assert(!isolation_check(&l,&d,1));
    for(unsigned f=0;f<40;f++){d=traffic_detail(f);assert(!isolation_check(&l,&d,1));}
    assert(traffic_selected==ISO_TRAFFIC_BYPASS);d=traffic_detail(40);d.traffic_draw.sample_prepares=1;
    assert(isolation_check(&l,&d,1)==2 && isolation_last_slot==5 && !traffic_selected);
    d=detail(0);isolation_button();assert(!isolation_check(&l,&d,1));
    traffic_draw_probe_select(ISO_TRAFFIC_BYPASS);shot_fail=1;
    assert(isolation_check(&l,&d,0)==2 && isolation_last_slot==6 && !isolation_last_ok && !traffic_selected);
    assert(resumes==6 && !paused && !enabled);
    puts("traffic runtime checks passed: matched normal/off/normal, live clock proof, no measurement I/O, cancel/movement/mismatch/write-failure restoration");
}
