#include "shadow_cost.h"
#if JGR_SHADOW_COST
#include <pspkernel.h>
#include <string.h>
ShadowCostFrame shadow_cost_current;
static ShadowCostTotal totals[SHADOW_COST_STAGES][2];
static unsigned cadence[SHADOW_COST_STAGES][2],pending;
typedef char ShadowCostBudget[(sizeof totals+sizeof cadence+sizeof shadow_cost_current+sizeof pending<=SHADOW_COST_BYTES)?1:-1];
static unsigned read_clock(void)
{shadow_cost_current.clock_reads++;return sceKernelGetSystemTimeLow();}
unsigned shadow_cost_storage(void){return sizeof totals+sizeof cadence+sizeof shadow_cost_current+sizeof pending;}
unsigned shadow_cost_switch_timed(unsigned phase)
{
    ShadowCostFrame *f=&shadow_cost_current;unsigned old=f->phase;
    if(phase>=SC_PHASES && phase!=SC_NONE){f->errors++;return old;}
    unsigned now=read_clock();
    if(old!=SC_NONE)f->phase_us[old]+=now-f->last;
    f->phase=phase;f->last=now;if(phase!=SC_NONE)f->calls[phase]++;
    return old;
}
void shadow_cost_begin(unsigned frame,unsigned stage,unsigned character,int gameplay)
{
    if(pending){shadow_cost_current.errors++;shadow_cost_finish();}
    memset(&shadow_cost_current,0,sizeof shadow_cost_current);ShadowCostFrame *f=&shadow_cost_current;
    f->phase=SC_NONE;if(stage>=SHADOW_COST_STAGES)return;
    f->frame=frame;f->stage=stage;f->character=character;f->gameplay=!!gameplay;pending=1;
    totals[stage][f->gameplay].frames++;
    f->enabled=!(cadence[stage][f->gameplay]++%SHADOW_COST_PERIOD);
    if(!f->enabled)return;
    /* Eight adjacent clock intervals, outside measured preparation.
       This estimates timestamp overhead only, never subtracts it. */
    unsigned start=read_clock(),now=start;
    for(unsigned i=0;i<8;i++)now=read_clock();
    f->calibration_us=now-start;shadow_cost_phase(SC_OTHER);f->prepare_start=f->last;
}
void shadow_cost_prepare_pause(void)
{
    ShadowCostFrame *f=&shadow_cost_current;if(!f->enabled)return;
    if(f->phase==SC_NONE || f->prepared){f->errors++;return;}
    shadow_cost_phase(SC_NONE);
    f->prepare_us+=f->last-f->prepare_start;
}
void shadow_cost_prepare_resume(void)
{
    ShadowCostFrame *f=&shadow_cost_current;if(!f->enabled)return;
    shadow_cost_phase(SC_OTHER);f->prepare_start=f->last;
}
void shadow_cost_prepare_end(void)
{
    if(!shadow_cost_current.enabled)return;
    shadow_cost_prepare_pause();shadow_cost_current.prepared=1;
}
void shadow_cost_finish(void)
{
    if(!pending)return;
    pending=0;ShadowCostFrame *f=&shadow_cost_current;
    if(!f->enabled)return;
    if(f->phase!=SC_NONE){f->errors++;shadow_cost_phase(SC_NONE);}
    unsigned sum=0;for(unsigned i=0;i<SC_WORLD_SUBMIT;i++)sum+=f->phase_us[i];
    if(!f->prepared || sum!=f->prepare_us)f->errors++;
    ShadowCostTotal *t=&totals[f->stage][f->gameplay];t->samples++;t->errors+=f->errors;
    if(f->character<16)t->characters|=1u<<f->character;
    t->prepare_us+=f->prepare_us;t->clock_reads+=f->clock_reads-9;t->calibration_us+=f->calibration_us;
    unsigned intervals=0;
    for(unsigned i=0;i<SC_PHASES;i++){t->phase_us[i]+=f->phase_us[i];t->calls[i]+=f->calls[i];intervals+=f->calls[i];}
    /* One timestamp interval per phase visit. Opening a span while inactive
       reads a clock but its latency precedes the measured interval. */
    t->clock_estimate_us+=(uint64_t)intervals*f->calibration_us/8;
    for(unsigned i=0;i<SC_COUNTERS;i++)t->work[i]+=f->work[i];
    if(t->samples==1 || f->prepare_us>t->max_prepare_us){t->max_prepare_us=f->prepare_us;t->worst=*f;}
    f->enabled=0;
}
void shadow_cost_snapshot(unsigned stage,int gameplay,ShadowCostTotal *out)
{
    if(stage>=SHADOW_COST_STAGES){memset(out,0,sizeof *out);return;}
    ShadowCostTotal *t=&totals[stage][!!gameplay];*out=*t;memset(t,0,sizeof *t);
}
#endif
