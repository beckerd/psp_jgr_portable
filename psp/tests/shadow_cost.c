#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "shadow_cost.h"
static unsigned now=UINT32_MAX-100u,reads;
unsigned sceKernelGetSystemTimeLow(void){reads++;return now+=10;}
static void nested(void)
{
    SHADOW_COST_SCOPE(transform,SC_CITY_TRANSFORM);now+=100;
    {SHADOW_COST_SCOPE(volume,SC_VOLUME);now+=200;}
    now+=20;
}
static void empty_frame(unsigned frame,unsigned stage,unsigned character,int gameplay)
{shadow_cost_begin(frame,stage,character,gameplay);shadow_cost_prepare_end();shadow_cost_finish();}
int main(void)
{
    ShadowCostTotal t;
    shadow_cost_begin(1,5,6,1);now+=5;nested();shadow_cost_prepare_end();
    now+=10000;{SHADOW_COST_SCOPE(world,SC_WORLD_SUBMIT);now+=50;}
    now+=8000;{SHADOW_COST_SCOPE(actors,SC_ACTOR_SUBMIT);now+=80;}
    shadow_cost_add(SC_CITY_VERTICES,123);shadow_cost_finish();shadow_cost_finish();
    unsigned before=reads;shadow_cost_snapshot(5,1,&t);assert(reads==before);
    assert(t.frames==1 && t.samples==1 && !t.errors && t.characters==(1u<<6));
    assert(t.prepare_us==375 && t.phase_us[SC_OTHER]==25 && t.phase_us[SC_CITY_TRANSFORM]==140 && t.phase_us[SC_VOLUME]==210);
    assert(t.phase_us[SC_WORLD_SUBMIT]==60 && t.phase_us[SC_ACTOR_SUBMIT]==90);
    assert(t.work[SC_CITY_VERTICES]==123 && t.clock_reads==10 && t.calibration_us==80 && t.clock_estimate_us==70);
    assert(t.worst.frame==1 && t.worst.character==6 && t.max_prepare_us==375);
    shadow_cost_snapshot(5,1,&t);assert(!t.frames && !t.samples);
    /* Independent cadence by stage and gameplay class, preserved through
       checkpoints; unsampled frames and repeated phases read no clock. */
    before=reads;empty_frame(2,5,6,1);assert(reads==before);
    for(unsigned i=2;i<=64;i++)empty_frame(i+1,5,i<=32?6:3,1);
    shadow_cost_snapshot(5,1,&t);assert(t.frames==64 && t.samples==2 && !t.errors);
    assert(t.characters==((1u<<6)|(1u<<3)) && t.prepare_us==20);
    empty_frame(100,5,3,0);shadow_cost_snapshot(5,0,&t);assert(t.frames==1 && t.samples==1);
    empty_frame(101,2,7,1);shadow_cost_snapshot(2,1,&t);assert(t.frames==1 && t.samples==1 && t.characters==(1u<<7));
    shadow_cost_begin(102,6,4,1);before=reads;
    {SHADOW_COST_SCOPE(same,SC_OTHER);assert(reads==before);}
    assert(reads==before);shadow_cost_phase(SC_PHASES);assert(reads==before);
    shadow_cost_prepare_end();shadow_cost_finish();shadow_cost_snapshot(6,1,&t);assert(t.errors==1);
    /* An unfinished frame is reported, never silently merged with the next. */
    shadow_cost_begin(103,3,2,1);shadow_cost_begin(104,3,2,1);shadow_cost_prepare_end();shadow_cost_finish();
    shadow_cost_snapshot(3,1,&t);assert(t.frames==2 && t.samples==1 && t.errors);
    before=reads;shadow_cost_begin(105,99,0,1);shadow_cost_finish();shadow_cost_snapshot(99,1,&t);
    assert(!t.frames && reads==before);
    shadow_cost_begin(106,1,0,1);now+=20;shadow_cost_prepare_pause();
    now+=90000;shadow_cost_prepare_resume();now+=40;shadow_cost_prepare_end();shadow_cost_finish();
    shadow_cost_snapshot(1,1,&t);assert(!t.errors && t.prepare_us==80 && t.phase_us[SC_OTHER]==80);
    assert(shadow_cost_storage()<16384);
    puts("shadow cost phases, clock wrap, sampling, checkpoints and exclusion checks passed");return 0;
}
