/* Coarse scopes only. Keep submission ownership separate from current CPU
   logic, which can run before the previous frame is presented. No log I/O. */
#include "grind_work.h"
#if JGR_GRIND_FOCUS && JGR_FPS_LOGGING
#include "grind_static.h"
static struct {GrindWork current,pending;unsigned before[GRIND_COUNTERS],frame,count,cadence,gang_active,gang_depth[GANG_COST_PHASES];
    GrindWorkWindow current_window,recent[16],slow[4];} grind_work;
typedef char GrindWorkBudget[(sizeof grind_work+64<=GRIND_WORK_BYTES)?1:-1];
void grind_work_add(unsigned kind,unsigned us)
{
    if(kind>=GRIND_TIMES)return;
    grind_work.current.us[kind]+=us;
#if JGR_GRIND_FRAME_COST
    interval_cost.work[kind]+=us;
#endif
}
static unsigned gang_cost_family(GangCost *g,unsigned key)
{
    for(unsigned i=0;i<7;i++)if(!g->family[i].calls || g->family[i].key==key){g->family[i].key=key;return i;}
    g->family[7].key=~0u;return 7; /* bounded overflow, explicitly labelled */
}
GangCostScope gang_cost_enter(unsigned phase,unsigned kind,unsigned mode,unsigned members)
{
    GangCostScope s={.phase=phase};GangCost *g=&grind_work.current.gang;
    if(!g->frames || phase>=GANG_COST_PHASES)return s;
    if(phase==GANG_COST_TOTAL) {
        if(grind_work.gang_active)return s;
        grind_work.gang_active=1;s.root=1;s.family=gang_cost_family(g,(kind<<8)|mode);
        g->family[s.family].calls++;g->family[s.family].members+=members;
    }else if(!grind_work.gang_active)return s;
    s.active=1;
    if(!grind_work.gang_depth[phase]++){
        g->calls[phase]++;
#if JGR_GRIND_FRAME_COST
        interval_cost.calls[phase]++;
#endif
        s.start=sceKernelGetSystemTimeLow();
    }
    return s;
}
void gang_cost_leave(GangCostScope *s)
{
    if(!s->active)return;
    if(!--grind_work.gang_depth[s->phase]) {
        unsigned us=sceKernelGetSystemTimeLow()-s->start;
        grind_work.current.gang.us[s->phase]+=us;
#if JGR_GRIND_FRAME_COST
        interval_cost.gang[s->phase]+=us;
#endif
        if(s->root)grind_work.current.gang.family[s->family].us+=us;
    }
    if(s->root)grind_work.gang_active=0;
}
static void gang_cost_merge(GangCost *a,const GangCost *b)
{
    a->frames+=b->frames;
    for(unsigned i=0;i<GANG_COST_PHASES;i++){a->us[i]+=b->us[i];a->calls[i]+=b->calls[i];}
    for(unsigned i=0;i<8;i++)if(b->family[i].calls) {
        unsigned j=b->family[i].key==~0u ? 7:gang_cost_family(a,b->family[i].key);
        a->family[j].key=j==7 ? ~0u:b->family[i].key;a->family[j].us+=b->family[i].us;
        a->family[j].calls+=b->family[i].calls;a->family[j].members+=b->family[i].members;
    }
}
static void grind_work_begin(void)
{
    memset(&grind_work.current,0,sizeof grind_work.current);
    grind_work.current.gang.frames=!(grind_work.cadence++&7u);
#if JGR_GRIND_FRAME_COST
    interval_cost.gang_samples+=grind_work.current.gang.frames;
#endif
    grind_static_me_totals(grind_work.before);
}
static void grind_work_submit(unsigned frame)
{
    grind_work.pending=grind_work.current;grind_work.frame=frame;
    unsigned totals[GRIND_COUNTERS];grind_static_me_totals(totals);
    for(unsigned i=0;i<GRIND_COUNTERS;i++)grind_work.pending.work[i]=totals[i]-grind_work.before[i];
}
int grind_work_pending(unsigned frame,GrindWork *out)
{if(frame!=grind_work.frame)return 0;*out=grind_work.pending;return 1;}
static void grind_work_seal(void)
{
    GrindWorkWindow *w=&grind_work.current_window;if(!w->frames)return;
    w->serial=++grind_work.count;grind_work.recent[(w->serial-1)%16]=*w;
    if(w->frames==60)for(unsigned i=0;i<4;i++)if(w->elapsed>grind_work.slow[i].elapsed) {
        for(unsigned k=3;k>i;k--)grind_work.slow[k]=grind_work.slow[k-1];grind_work.slow[i]=*w;break;
    }
    memset(w,0,sizeof *w);
}
static void grind_work_present(const FpsProfileFrame *f,unsigned elapsed,unsigned ge,unsigned vblank,int probe)
{
    if(f->stage!=6 || probe || !elapsed){grind_work_seal();return;}
    GrindWork data;if(!grind_work_pending(f->scene.frame,&data))return;
#if JGR_GRIND_FRAME_COST
    frame_cost_present(f,elapsed,ge,vblank);
#else
    (void)vblank;
#endif
    GrindWorkWindow *w=&grind_work.current_window;
    if(!w->frames)w->first=f->scene.frame;
    w->last=f->scene.frame;w->zone=f->scene.zone;w->frames++;w->elapsed+=elapsed;w->ge+=ge;
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)w->cpu+=f->cpu_us[i];
    w->player+=f->cpu_us[LOGIC_PLAYER];w->camera+=f->player_us[FPS_PLAYER_CAMERA];
    w->prepare+=f->cpu_us[FPS_CPU_CITY_PREP];w->draw+=f->cpu_us[FPS_CPU_DRAW+GFX_STAGE];w->gangs+=f->cpu_us[LOGIC_GANGS];
    for(unsigned i=0;i<GRIND_TIMES;i++)w->detail.us[i]+=data.us[i];
    for(unsigned i=0;i<GRIND_COUNTERS;i++)w->detail.work[i]+=data.work[i];
    gang_cost_merge(&w->detail.gang,&data.gang);
    if(w->frames==60)grind_work_seal();
}
unsigned grind_work_window_count(void){return grind_work.count;}
int grind_work_window(unsigned serial,GrindWorkWindow *out)
{
    if(!serial || serial>grind_work.count)return 0;
    if(grind_work.count-serial<16){*out=grind_work.recent[(serial-1)%16];return 1;}
    for(unsigned i=0;i<4;i++)if(grind_work.slow[i].serial==serial){*out=grind_work.slow[i];return 1;}
    return 0;
}
#else
#define grind_work_begin() ((void)0)
#define grind_work_submit(frame) ((void)0)
#define grind_work_seal() ((void)0)
#define grind_work_present(f,elapsed,ge,vblank,probe) ((void)0)
#endif
