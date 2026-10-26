#include <assert.h>
#include <stdio.h>
#include "spike_capture.h"
#include "view_capture.h"
#include "viewer_controls.h"

int main(void)
{
    ViewerSelect select={0};
    assert(!viewer_select_pressed(&select,PSP_CTRL_SELECT,PSP_CTRL_SELECT,10));
    assert(viewer_select_pressed(&select,0,0,20)==PSP_CTRL_START);
    assert(!viewer_select_pressed(&select,PSP_CTRL_SELECT,PSP_CTRL_SELECT,100));
    assert(!viewer_select_pressed(&select,PSP_CTRL_SELECT,0,3000100));
    assert(select.stats && !viewer_select_pressed(&select,0,0,3000101));
    fps_profile_frame_begin(100);fps_profile_gameplay(1,1);
    fps_profile_phase(FPS_CPU_LOGIC+LOGIC_PLAYER,200);
    FpsPlayerScope world=fps_profile_player_enter(FPS_PLAYER_WORLD,220);
    fps_profile_player_leave(&world,250);
    fps_profile_player_ticks(2);fps_profile_phase(FPS_CPU_CITY_PREP,300);
    fps_profile_stop(350);fps_profile_work(77,9,1,0);fps_profile_submit();
    FpsProfileTotal submitted,again;
    assert(fps_profile_pending(&submitted));
    assert(submitted.player_us[FPS_PLAYER_WORLD]==30 && submitted.player_us[FPS_PLAYER_REMAINDER]==70);
    assert(submitted.cpu_us[FPS_CPU_CITY_PREP]==50 && submitted.ped_wait_us==77);
    assert(submitted.player_ticks==2 && submitted.elapsed_us==0);
    fps_profile_frame_begin(400);fps_profile_gameplay(1,1);
    assert(fps_profile_pending(&again) && !memcmp(&submitted,&again,sizeof again));
    fps_profile_present(50000,2,3);assert(!fps_profile_pending(&again));
    SpikeCapture history;spike_capture_init(&history,1);
    ViewCapture control={0};unsigned frame=0;
    unsigned pressed=3,held=7;view_capture_button(&control,1,&pressed,&held);
    assert(control.requested && pressed==2 && held==6);control.requested=0;
    pressed=0;held=5;view_capture_button(&control,1,&pressed,&held);
    assert(!control.requested && held==4); /* held capture never leaks into gameplay */
    /* A permanently slow view must remain playable until the user asks. */
    for(;frame<200;frame++) {
        SpikeFrame f={.frame=frame,.generation=7,.eligible=1,.present_us=50000};
        assert(spike_capture_record(&history,&f));assert(!history.fired);
        assert(view_capture_complete(&control,1,frame,7,history.count)==VIEW_CAPTURE_IDLE);
    }
    for(unsigned capture=0;capture<2;capture++) {
        view_capture_request(&control);
        assert(view_capture_complete(&control,1,frame++,7,history.count)==VIEW_CAPTURE_BEGIN);
        unsigned warmup=0,samples=0,saves=0;
        while(control.remaining) {
            unsigned level=view_capture_level(&control);warmup+=level==1;samples+=level==2;
            view_capture_request(&control); /* repeated requests cannot queue another capture */
            int action=view_capture_complete(&control,1,frame++,7,history.count);
            saves+=action==VIEW_CAPTURE_SAVE;
        }
        assert(warmup==2 && samples==8 && saves==1 && !control.requested);
        assert(view_capture_complete(&control,1,frame++,7,history.count)==VIEW_CAPTURE_IDLE);
    }
    view_capture_request(&control);
    assert(view_capture_complete(&control,1,frame++,7,0)==VIEW_CAPTURE_CANCEL);
    view_capture_request(&control);
    assert(view_capture_complete(&control,1,frame++,7,64)==VIEW_CAPTURE_BEGIN);
    assert(view_capture_complete(&control,1,frame++,8,64)==VIEW_CAPTURE_CANCEL);
    view_capture_request(&control);
    assert(view_capture_complete(&control,1,frame++,8,64)==VIEW_CAPTURE_BEGIN);
    assert(view_capture_complete(&control,0,frame++,8,64)==VIEW_CAPTURE_CANCEL);
    assert(!control.remaining && !control.requested);
    assert(!spike_capture_context_valid(1,0,0,0,SPIKE_CAPTURE_HOME_BUTTON));
    assert(!spike_capture_context_valid(1,1,0,0,0));
    SpikeFrame invalid={.generation=9};spike_capture_record(&history,&invalid);
    assert(!history.count && !history.armed_streak);
    /* Automatic spike mode retains its original one-shot threshold. */
    spike_capture_init(&history,1);
    for(unsigned i=1;i<=SPIKE_CAPTURE_WARMUP;i++) {
        SpikeFrame f={.frame=i,.generation=1,.eligible=1,.present_us=50000};
        assert(spike_capture_observe(&history,&f)==(i==SPIKE_CAPTURE_WARMUP));
    }
    assert(history.fired);
    assert(spike_capture_history(&history,history.count-1)->frame==SPIKE_CAPTURE_WARMUP);
    puts("view capture checks passed");return 0;
}
