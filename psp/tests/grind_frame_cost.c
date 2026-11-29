/* Drive the same submitted-frame ownership and swap clocks as the game. */
#define JGR_GRIND_FRAME_COST 1
#define JGR_GRIND_FOCUS 1
#define JGR_FPS_LOGGING 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "fps_profile.c"

static unsigned audio_clock=UINT32_MAX-1500,audio_step=123,swap_time=UINT32_MAX-100000,serial;
static unsigned me[GRIND_RENDER_COUNTERS];
static int audio_available=1;
int frame_cost_audio_clock(unsigned *value)
{
    *value=audio_clock;
    return audio_available;
}
void grind_static_me_totals(unsigned out[8]){memset(out,0,8*sizeof *out);}
void chars_grind_me_profile(unsigned out[GRIND_RENDER_COUNTERS]){memcpy(out,me,sizeof me);}
const char *crash_build_id(void){return "frame_cost_test";}

static void present(unsigned elapsed,unsigned cpu,unsigned ge,unsigned vblank,int gameplay)
{
    serial++;
    FpsProfileScene scene={.frame=serial,.zone=37,.position={serial,.5f,-1.f}};
    fps_profile_frame_begin(swap_time);
    fps_profile_scene(&scene,0,0,0,0);
    fps_profile_gameplay(6,gameplay);
    if(gameplay){
        fps_profile_phase(LOGIC_PLAYER,swap_time);
        GangCostScope root=gang_cost_enter(GANG_COST_TOTAL,3,0,2);
        GangCostScope floor=gang_cost_enter(GANG_COST_FLOOR,0,0,0);
        now+=199;
        gang_cost_leave(&floor);
        gang_cost_leave(&root);
        frame_cost_shadow_end(FRAME_COST_SHADOW_WORLD,now-99);
        fps_profile_stop(swap_time+cpu);
    }
    fps_profile_submit();
    audio_clock+=audio_step;
    me[GRIND_RENDER_QUEUED_SIGNS]+=2;
    me[GRIND_RENDER_TICKS]+=10;
    swap_time+=elapsed;
    fps_profile_present(swap_time,ge,vblank);
}

static char *read_report(const char *path)
{
    FILE *f=fopen(path,"rb");
    assert(f && !fseek(f,0,SEEK_END));
    long bytes=ftell(f);
    assert(bytes>0 && !fseek(f,0,SEEK_SET));
    char *s=malloc((size_t)bytes+1);
    assert(s && fread(s,1,(size_t)bytes,f)==(size_t)bytes);
    s[bytes]=0;
    assert(!fclose(f));
    return s;
}

static void check_overlapping_logic(int active_fence)
{
    /* The game submits A, starts B's logic, then presents A at gfx_begin.
       B's 17 ms gang update belongs to the just-finished physical interval. */
    fps_profile_break();
    present(33000,1000,0,0,1);
    unsigned a_frame=++serial;
    FpsProfileScene scene={.frame=a_frame,.zone=37};
    fps_profile_frame_begin(swap_time);
    fps_profile_gameplay(6,1);
    fps_profile_scene(&scene,0,0,0,0);
    fps_profile_phase(FPS_CPU_DRAW+GFX_STAGE,swap_time);
    fps_profile_stop(swap_time+2000);
    fps_profile_submit();

    scene.frame=++serial;
    fps_profile_frame_begin(swap_time+4000);
    fps_profile_gameplay(6,1);
    FpsPlayerScope camera={0};
    if(active_fence){
        /* Early shadow submission can fence inside a running phase. Only
           the 40 ms preceding the fence and the 7 ms after it are CPU work. */
        fps_profile_phase(LOGIC_PLAYER,swap_time+4000);
        camera=fps_profile_player_enter(FPS_PLAYER_CAMERA,swap_time+4000);
    }else{
        fps_profile_phase(LOGIC_GANGS,swap_time+4000);
        fps_profile_stop(swap_time+21000);
    }
    swap_time+=50000;
    frame_cost_pacing(3,100,800);
    fps_profile_present(swap_time,5000,1000);
    unsigned draw_start=swap_time;
    if(active_fence){
        draw_start+=7000;
        fps_profile_player_leave(&camera,draw_start);
        fps_profile_stop(draw_start);
    }
    fps_profile_phase(FPS_CPU_DRAW+GFX_STAGE,draw_start);
    fps_profile_stop(draw_start+4000);
    fps_profile_scene(&scene,0,0,0,0);
    fps_profile_submit();
    swap_time+=33000;
    frame_cost_pacing(2,500,3200);
    fps_profile_present(swap_time,2000,4000);
    frame_cost_button();
    frame_cost_save();

    char *text=read_report(active_fence?"data/log/framecost_006.txt":"data/log/framecost_005.txt");
    const char *row=strstr(text,active_fence?"\nCamera ":"\nGang logic ");
    double all,fast,slow;
    assert(row && sscanf(row,active_fence?" Camera %lf %lf %lf":" Gang logic %lf %lf %lf",&all,&fast,&slow)==3);
    if(active_fence)assert(all==23.5 && fast==7 && slow==40);
    else assert(all==8.5 && fast==0 && slow==17);
    assert(strstr(text,"1_refresh=0 2_refreshes=1 3_refreshes=1 4_or_more=0 unknown=0"));
    assert(strstr(text,"Graphics fence wait: 2.000 -> 5.000 ms; display wait: 3.200 -> 0.800 ms"));
    row=strstr(text,"\nRetire graphics resources");
    assert(row && sscanf(row," Retire graphics resources %lf %lf %lf",&all,&fast,&slow)==3);
    assert(all==.3 && fast==.5 && slow==.1);
    row=strstr(text,"\nSwap and bookkeeping");
    assert(row && sscanf(row," Swap and bookkeeping %lf %lf %lf",&all,&fast,&slow)==3);
    assert(all==.2 && fast==.3 && slow==.1);
    const char *growth=strstr(text,"\nLargest increases in main-thread ms");
    assert(growth);growth=strchr(growth+1,'\n')+1;
    double change;
    assert(sscanf(growth,active_fence?"Player logic %lf":"Gang logic %lf",&change)==1);
    assert(change==(active_fence ? 33.:17.));
    const char *raw=strstr(text,"\nframe zone x y z");
    assert(raw);raw=strchr(raw+1,'\n')+1;
    for(unsigned i=0;i<2;i++){
        unsigned frame,elapsed,cpu;
        assert(sscanf(raw,"%u %*d %*f %*f %*f %u %*u %*u %u",&frame,&elapsed,&cpu)==3);
        assert(frame==a_frame+i && elapsed==(i ? 33000u:50000u));
        if(active_fence)assert(cpu==(i ? 11000u:42000u));
        else assert(cpu==(i ? 4000u:19000u));
        raw=strchr(raw,'\n')+1;
    }
    free(text);
}

int main(void)
{
    frame_cost_button();
    assert(!frame_cost_pending() && strstr(frame_cost_hud(0),"WARMING UP"));
    assert(!frame_cost_hud(FRAME_COST_HUD_LINES));
    for(unsigned frame=1;frame<=69;frame++){
        audio_available=frame!=32;
        if(frame==63)present(80000,60000,20000,5000,1);
        else if(frame%2)present(50000,40000,9000,3000,1);
        else present(34000,16000,1000,5000,1);
    }
    frame_cost_button();
    frame_cost_button();
    assert(frame_cost_pending());
    present(999999,888888,1,1,1);
    fps_profile_break();
    frame_cost_save();
    assert(!frame_cost_pending() && strstr(frame_cost_hud(0),"WRITE ERROR"));
    present(999999,888888,1,1,1);
    present(999999,888888,1,1,1);
    assert(!mkdir("data",0700) && !mkdir("data/log",0700));
    FILE *existing=fopen("data/log/framecost_001.txt","wb");
    assert(existing && fputs("old\n",existing)>=0 && !fclose(existing));
    frame_cost_button();
    frame_cost_save();
    assert(!frame_cost_pending() && strstr(frame_cost_hud(0),"SAVED 002"));
    assert(strstr(frame_cost_hud(2),"Player logic"));
    char *old=read_report("data/log/framecost_001.txt");
    assert(!strcmp(old,"old\n"));free(old);
    char *result=read_report("data/log/framecost_002.txt");
    assert(strstr(result,"frames=60 first=10 last=69"));
    assert(strstr(result,"p95_ms=50.000 worst_ms=80.000"));
    assert(strstr(result,"frames_at_or_below_34ms=30 frames_over_34ms=30"));
    assert(strstr(result,"worst_frame=63 zone=37 position=63.00,0.50,-1.00"));
    assert(strstr(result,"<=34ms before_fence_ms=28.000 main_scopes_ms=16.000 outside_main_scopes_ms=+12.000"));
    assert(strstr(result,">34ms before_fence_ms=38.567 main_scopes_ms=40.667 outside_main_scopes_ms=-2.100"));
    assert(strstr(result,"gang_sample_frames=7 floor_calls=7 cohort=slow"));
    assert(strstr(result,"gang_sample_frames=0 floor_calls=0 cohort=fast"));
    assert(strstr(result,"Audio mixer scheduled CPU ms/frame=0.123 over 58 presentation intervals"));
    assert(strstr(result,"queued signs=120 lifts=0 lights=0 late_passes=0 completed_worker_ticks=600"));
    const char *rows=strstr(result,"\nframe zone x y z");
    assert(rows);rows=strchr(rows+1,'\n')+1;
    for(unsigned i=10;i<=69;i++){
        unsigned frame,elapsed,cpu,sampled,floor_us,calls;
        assert(sscanf(rows,"%u %*d %*f %*f %*f %u %*u %*u %u %u %u %u",
                      &frame,&elapsed,&cpu,&sampled,&floor_us,&calls)==6);
        assert(frame==i && elapsed==(i==63 ? 80000u:i%2 ? 50000u:34000u));
        assert(cpu==(i==63 ? 60000u:i%2 ? 40000u:16000u));
        assert(sampled==(i%8==1) && calls==sampled && floor_us==200*sampled);
        rows=strchr(rows,'\n')+1;
    }
    assert(!*rows);free(result);

    /* Pause invalidates the old history and the first interval on resume. */
    unsigned before=serial;
    present(30000,1,2,3,1);
    present(2000000,5,0,0,0);
    frame_cost_button();
    assert(!frame_cost_pending());
    present(1500000,1,2,3,1);
    frame_cost_button();
    assert(!frame_cost_pending());
    present(31000,500,400,300,1);
    frame_cost_button();
    frame_cost_save();
    result=read_report("data/log/framecost_003.txt");
    char expected[80];
    snprintf(expected,sizeof expected,"frames=1 first=%u last=%u",before+4,before+4);
    assert(strstr(result,expected) && strstr(result,"frames_at_or_below_34ms=1 frames_over_34ms=0"));
    assert(strstr(result,"mean_ms=31.000") && strstr(frame_cost_hud(2),"TOP"));
    free(result);

    /* Once rename succeeds a sync-only retry must preserve the same file,
       reported slot, HUD, and valid silent-mixer measurement. */
    audio_step=0;
    fps_profile_break();
    for(unsigned i=0;i<3;i++)present(31000,500,400,300,1);
    frame_cost_button();
    sync_fail=1;
    frame_cost_save();
    assert(strstr(frame_cost_hud(0),"WRITE ERROR") && !frame_cost_pending());
    char *unsynced=read_report("data/log/framecost_004.txt");
    assert(strstr(unsynced,"Audio mixer scheduled CPU ms/frame=0.000 over 1 presentation intervals"));
    frame_cost_button();
    sync_fail=0;
    frame_cost_save();
    assert(strstr(frame_cost_hud(0),"SAVED 004") && strstr(frame_cost_hud(2),"TOP"));
    result=read_report("data/log/framecost_004.txt");
    assert(!strcmp(unsynced,result) && access("data/log/framecost_005.txt",F_OK)!=0);
    free(result);free(unsynced);
    check_overlapping_logic(0);
    check_overlapping_logic(1);
    return 0;
}
