/* Included by the FPS profiler in the direct-boot Grind Square diagnostic.
   Freeze completed presentations at button-down. Rank and write them only
   after the GE fence, outside the recorded interval. */
#include "grind_work.h"
#include "grind_render.h"
#if JGR_GRIND_TOUR
#include "grind_tour.h"
#endif
#include "crash.h"
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pspiofilemgr.h>

enum { COST_HISTORY=60, COST_ON_TIME_US=34000 };
enum { COST_ELAPSED,COST_GE,COST_DISPLAY,COST_RETIRE,COST_SWAP,COST_CLOCKS };
enum { COST_ALL,COST_FAST,COST_SLOW,COST_COHORTS };

/* The render thread submits a frame, then runs the next simulation before the
   previous frame's fence. Charge each measured delta to the physical swap
   interval in which it occurred, independently of submission ownership. */
static struct {
    unsigned cpu[FPS_CPU_PHASES],player[FPS_PLAYER_PHASES],props[FPS_PROP_PHASES],shadow[FRAME_COST_SHADOWS];
    unsigned work[GRIND_TIMES],gang_samples,gang[GANG_COST_PHASES],calls[GANG_COST_PHASES];
    unsigned pacing,refreshes,retire_us,display_us;
} interval_cost;
void frame_cost_pacing(unsigned refreshes,unsigned retire_us,unsigned display_us)
{
    interval_cost.pacing=1;interval_cost.refreshes=refreshes;
    interval_cost.retire_us=retire_us;interval_cost.display_us=display_us;
}
static void frame_cost_boundary(void){memset(&interval_cost,0,sizeof interval_cost);}

typedef struct {
    unsigned frame,refreshes;int zone;float position[3];
    unsigned time[COST_CLOCKS],cpu[FPS_CPU_PHASES],player[FPS_PLAYER_PHASES],props[FPS_PROP_PHASES];
    unsigned shadow[FRAME_COST_SHADOWS],work[GRIND_TIMES];
    unsigned gang_samples,gang[GANG_COST_PHASES],calls[GANG_COST_PHASES];
    unsigned mixer_valid,mixer_us,me_sign_jobs,me_lift_jobs,me_light_jobs,me_late,me_ticks;
} CostFrame;
typedef struct {
    unsigned frames,samples,mixer_frames;
    uint64_t time[COST_CLOCKS],cpu[FPS_CPU_PHASES],player[FPS_PLAYER_PHASES],props[FPS_PROP_PHASES];
    uint64_t shadow[FRAME_COST_SHADOWS],work[GRIND_TIMES],gang[GANG_COST_PHASES],calls[GANG_COST_PHASES],mixer_us;
} CostTotal;
static struct {
    CostFrame ring[COST_HISTORY];
    unsigned next,count,pending,failed,sync_slot,hud_frames,previous_audio,audio_valid,previous_me[GRIND_RENDER_COUNTERS],me_valid;
    char hud[FRAME_COST_HUD_LINES][80],io_error[80];
} cost;
typedef char FrameCostBudget[(sizeof cost+sizeof interval_cost<=GRIND_FRAME_COST_BYTES)?1:-1];

static const char *const cost_cpu_names[]={
    "Other gameplay","Player logic","Rival logic","NPC logic","Mission","Can logic","Gang logic",
    "Other rendering","Sky","City draw","Props","Actors","Effects","HUD","Tags",
    "City preparation","Pedestrian proxies","Pedestrian occlusion","Pose preparation","Pedestrian queue","NPC draw","Pedestrian submit"
};
static const char *const cost_player_names[]={"Player remainder","NPC wait","World collision","Traffic","Prop contacts",
    "Vehicle contacts","Camera","Player audio"};
static const char *const cost_prop_names[]={"Prop remainder","Placed objects","Traffic / shadows","Doors and barriers",
    "Other scenery","Combat visuals","Kogane house","Kogane cover","Street props","Flashing lights","Elevators","Signs"};
static const char *const cost_gang_names[]={"Gang tick","Navigation","Floor checks","Obstacles","Contact"};
static const char *const cost_shadow_names[]={"Offer shadow work","World pass and receiver setup","Receiver finish"};
static const char *const cost_work_names[]={"Graph lookup","Formation parents","Gang decisions","Attached poses","Sign queue","Sign import"};
#define COST_ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
typedef char FrameCostNames[(COST_ARRAY_SIZE(cost_cpu_names)==FPS_CPU_PHASES &&
    COST_ARRAY_SIZE(cost_player_names)==FPS_PLAYER_PHASES && COST_ARRAY_SIZE(cost_prop_names)==FPS_PROP_PHASES &&
    COST_ARRAY_SIZE(cost_gang_names)==GANG_COST_PHASES && COST_ARRAY_SIZE(cost_work_names)==GRIND_TIMES)?1:-1];

static void frame_cost_break(void)
{
    /* Once frozen, both a safe-point break and a failed write retain the capture. */
    if(!cost.pending && !cost.failed)cost.count=cost.next=0;
    cost.audio_valid=cost.me_valid=0;frame_cost_boundary();
}
static void frame_cost_present(const FpsProfileFrame *f,unsigned elapsed,unsigned ge,unsigned display)
{
    if(cost.pending || cost.failed)return;
    if(cost.hud_frames)cost.hud_frames--;
    CostFrame *r=&cost.ring[cost.next];
    r->frame=f->scene.frame;r->zone=f->scene.zone;
    memcpy(r->position,f->scene.position,sizeof r->position);
    r->time[COST_ELAPSED]=elapsed;r->time[COST_GE]=ge;r->time[COST_DISPLAY]=display;
    r->refreshes=interval_cost.refreshes;r->time[COST_RETIRE]=r->time[COST_SWAP]=0;
    if(interval_cost.pacing && interval_cost.display_us<=display && interval_cost.retire_us<=display-interval_cost.display_us){
        r->time[COST_DISPLAY]=interval_cost.display_us;
        r->time[COST_RETIRE]=interval_cost.retire_us;
        r->time[COST_SWAP]=display-interval_cost.display_us-interval_cost.retire_us;
    }
    memcpy(r->cpu,interval_cost.cpu,sizeof r->cpu);memcpy(r->player,interval_cost.player,sizeof r->player);
    memcpy(r->props,interval_cost.props,sizeof r->props);memcpy(r->shadow,interval_cost.shadow,sizeof r->shadow);
    memcpy(r->work,interval_cost.work,sizeof r->work);
    r->gang_samples=interval_cost.gang_samples;memcpy(r->gang,interval_cost.gang,sizeof r->gang);memcpy(r->calls,interval_cost.calls,sizeof r->calls);
    unsigned audio=0,valid=frame_cost_audio_clock(&audio);
    r->mixer_valid=valid && cost.audio_valid;r->mixer_us=r->mixer_valid ? audio-cost.previous_audio:0;
    cost.previous_audio=audio;cost.audio_valid=valid;
    unsigned me[GRIND_RENDER_COUNTERS];chars_grind_me_profile(me);
#define COST_ME_DELTA(i) (cost.me_valid ? me[i]-cost.previous_me[i]:0)
    r->me_sign_jobs=COST_ME_DELTA(GRIND_RENDER_QUEUED_SIGNS);r->me_lift_jobs=COST_ME_DELTA(GRIND_RENDER_QUEUED_LIFTS);
    r->me_light_jobs=COST_ME_DELTA(GRIND_RENDER_QUEUED_LIGHTS);r->me_late=COST_ME_DELTA(GRIND_RENDER_LATE_PASSES);
    r->me_ticks=COST_ME_DELTA(GRIND_RENDER_TICKS);
#undef COST_ME_DELTA
    memcpy(cost.previous_me,me,sizeof me);cost.me_valid=1;
#if JGR_GRIND_TOUR
    if(grind_tour_view()){
        unsigned cpu=0;for(unsigned i=0;i<FPS_CPU_PHASES;i++)cpu+=r->cpu[i];
        const GrindTourSample sample={
            .frame=r->frame,.elapsed=elapsed,.ge_wait=ge,.display_wait=r->time[COST_DISPLAY],
            .retire=r->time[COST_RETIRE],.refreshes=r->refreshes,.cpu=cpu,.player=r->cpu[LOGIC_PLAYER],
            .gangs=r->cpu[LOGIC_GANGS],.floor=r->gang[GANG_COST_FLOOR],.floor_samples=r->gang_samples,
            .city_prep=r->cpu[FPS_CPU_CITY_PREP],.city_draw=r->cpu[FPS_CPU_DRAW+GFX_STAGE],
            .props=r->cpu[FPS_CPU_DRAW+GFX_PROPS],.actors=r->cpu[FPS_CPU_DRAW+GFX_ACTORS],
            .city_tri=f->geometry_triangles[FPS_GEOMETRY_CITY_NEAR]+f->geometry_triangles[FPS_GEOMETRY_CITY_FAR]+
                f->geometry_triangles[FPS_GEOMETRY_CITY_UNCLASSIFIED],.far_tri=f->geometry_triangles[FPS_GEOMETRY_CITY_FAR],.sign_tri=f->grind_sign_triangles
        };
        grind_tour_sample(&sample);
    }
#endif
    cost.next=(cost.next+1)%COST_HISTORY;if(cost.count<COST_HISTORY)cost.count++;
}
void frame_cost_button(void)
{
    if(cost.count)cost.pending=1;
    else {
        snprintf(cost.hud[0],sizeof cost.hud[0],"WARMING UP - SKATE AND PRESS TRIANGLE AGAIN");
        for(unsigned i=1;i<FRAME_COST_HUD_LINES;i++)cost.hud[i][0]=0;
        cost.hud_frames=45;
    }
}
int frame_cost_pending(void){return cost.pending;}
const char *frame_cost_hud(unsigned row)
{
    if(row>=FRAME_COST_HUD_LINES)return NULL;
    if(cost.failed)return row==0 ? cost.io_error:NULL;
    if(cost.hud_frames)return cost.hud[row];
    return row==0 ? "TRIANGLE  CAPTURE LAST 60 FRAMES":NULL;
}
static void cost_add(CostTotal *t,const CostFrame *r)
{
    t->frames++;t->samples+=r->gang_samples;t->mixer_frames+=r->mixer_valid;t->mixer_us+=r->mixer_us;
#define COST_ADD(field) for(unsigned i=0;i<COST_ARRAY_SIZE(t->field);i++)t->field[i]+=r->field[i]
    COST_ADD(time);COST_ADD(cpu);COST_ADD(player);COST_ADD(props);COST_ADD(work);
    COST_ADD(shadow);COST_ADD(gang);COST_ADD(calls);
#undef COST_ADD
}
static double cost_ms(uint64_t us,unsigned frames){return frames ? (double)us/(1000.*frames):0.;}
static uint64_t cost_cpu_total(const uint64_t us[FPS_CPU_PHASES])
{
    uint64_t sum=0;
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)sum+=us[i];
    return sum;
}
static void cost_rank(const uint64_t *us,unsigned order[FPS_CPU_PHASES])
{
    for(unsigned i=0;i<FPS_CPU_PHASES;i++){
        unsigned j=i;
        while(j && us[i]>us[order[j-1]]){order[j]=order[j-1];j--;}
        order[j]=i;
    }
}
static void cost_row(FILE *out,const char *name,const CostTotal t[],size_t member,unsigned offset,int sampled)
{
    fprintf(out,"%-30s",name);
    for(unsigned i=0;i<COST_COHORTS;i++){
        const uint64_t *values=(const uint64_t *)((const char *)&t[i]+member);
        unsigned n=sampled ? t[i].samples:t[i].frames;
        if(n)fprintf(out," %9.3f",cost_ms(values[offset],n));else fputs("        --",out);
    }
    fputc('\n',out);
}
static void cost_section(FILE *out,const char *title,const char *const names[],unsigned n,
                         const CostTotal t[],size_t member,int sampled)
{
    fprintf(out,"\n%s\n",title);
    for(unsigned i=0;i<n;i++)cost_row(out,names[i],t,member,i,sampled);
}
static void cost_report(FILE *out,unsigned slot)
{
    CostTotal t[COST_COHORTS]={0},pace[2]={0};
    unsigned refresh_bins[5]={0};
    unsigned sorted[COST_HISTORY],worst_index=0,first=(cost.next+COST_HISTORY-cost.count)%COST_HISTORY;
    unsigned me_signs=0,me_lights=0,me_lifts=0,me_late=0;uint64_t me_ticks=0;
    for(unsigned i=0;i<cost.count;i++){
        unsigned index=(first+i)%COST_HISTORY;
        const CostFrame *r=&cost.ring[index];
        unsigned time=r->time[COST_ELAPSED],j=i;
        while(j && sorted[j-1]>time){sorted[j]=sorted[j-1];j--;}
        sorted[j]=time;
        if(!i || time>cost.ring[worst_index].time[COST_ELAPSED])worst_index=index;
        refresh_bins[r->refreshes<4 ? r->refreshes:4]++;
        if(r->refreshes)cost_add(&pace[r->refreshes>2],r);
        cost_add(&t[COST_ALL],r);cost_add(&t[time<=COST_ON_TIME_US ? COST_FAST:COST_SLOW],r);
        me_signs+=r->me_sign_jobs;me_lifts+=r->me_lift_jobs;me_lights+=r->me_light_jobs;
        me_late+=r->me_late;me_ticks+=r->me_ticks;
    }
    const CostFrame *worst=&cost.ring[worst_index],*last=&cost.ring[(cost.next+COST_HISTORY-1)%COST_HISTORY];
    unsigned n=cost.count,rank[FPS_CPU_PHASES];
    cost_rank(t[COST_SLOW].frames ? t[COST_SLOW].cpu:t[COST_ALL].cpu,rank);
    double fps=n*1e6/t[0].time[COST_ELAPSED],ms=cost_ms(t[0].time[COST_ELAPSED],n);
    fprintf(out,"JGR_FRAME_COST version=1 build=%s stage=6 capture=%03u\n",crash_build_id(),slot);
    fprintf(out,"frames=%u first=%u last=%u measured_fps=%.2f mean_ms=%.3f p95_ms=%.3f worst_ms=%.3f\n",
        n,cost.ring[first].frame,last->frame,fps,ms,sorted[(n*95+99)/100-1]/1000.,sorted[n-1]/1000.);
    fprintf(out,"frames_at_or_below_34ms=%u frames_over_34ms=%u target_ms=33.333\n",t[COST_FAST].frames,t[COST_SLOW].frames);
    fprintf(out,"hardware_display_intervals: 1_refresh=%u 2_refreshes=%u 3_refreshes=%u 4_or_more=%u unknown=%u\n",
        refresh_bins[1],refresh_bins[2],refresh_bins[3],refresh_bins[4],refresh_bins[0]);
    fprintf(out,"worst_frame=%u zone=%d position=%.2f,%.2f,%.2f\n",worst->frame,worst->zone,
        (double)worst->position[0],(double)worst->position[1],(double)worst->position[2]);
    fputs("Mean ms per frame. Columns group by measured presentation interval. -- means no samples.\n"
          "                                  All     <=34ms      >34ms\n",out);
    cost_row(out,"Presentation interval",t,offsetof(CostTotal,time),COST_ELAPSED,0);
    cost_row(out,"Graphics fence wait",t,offsetof(CostTotal,time),COST_GE,0);
    cost_row(out,"Display wait",t,offsetof(CostTotal,time),COST_DISPLAY,0);
    cost_row(out,"Retire graphics resources",t,offsetof(CostTotal,time),COST_RETIRE,0);
    cost_row(out,"Swap and bookkeeping",t,offsetof(CostTotal,time),COST_SWAP,0);
    for(unsigned i=0;i<COST_COHORTS;i++){
        if(!t[i].frames)continue;
        double cpu=cost_ms(cost_cpu_total(t[i].cpu),t[i].frames);
        double outside=cost_ms(t[i].time[COST_ELAPSED],t[i].frames)-cost_ms(t[i].time[COST_GE]+t[i].time[COST_DISPLAY]+t[i].time[COST_RETIRE]+t[i].time[COST_SWAP],t[i].frames);
        fprintf(out,"%s before_fence_ms=%.3f main_scopes_ms=%.3f outside_main_scopes_ms=%+.3f\n",
            i==COST_ALL?"All":i==COST_FAST?"<=34ms":">34ms",outside,cpu,outside-cpu);
    }
    fputs("\nMain-thread phases ranked by mean cost on frames over 34 ms (all frames when none exceed 34 ms)\n",out);
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)cost_row(out,cost_cpu_names[rank[i]],t,offsetof(CostTotal,cpu),rank[i],0);
    if(pace[0].frames && pace[1].frames){
        fputs("\nLargest increases in main-thread ms when a frame took 3+ display refreshes vs 1-2\n",out);
        double growth[FPS_CPU_PHASES];
        for(unsigned i=0;i<FPS_CPU_PHASES;i++)
            growth[i]=cost_ms(pace[1].cpu[i],pace[1].frames)-cost_ms(pace[0].cpu[i],pace[0].frames);
        for(unsigned row=0;row<3;row++){
            unsigned top=0;
            for(unsigned i=1;i<FPS_CPU_PHASES;i++)if(growth[i]>growth[top])top=i;
            if(growth[top]<=0.)break;
            fprintf(out,"%-25s %+7.3f ms (%5.2f -> %5.2f)\n",cost_cpu_names[top],growth[top],
                cost_ms(pace[0].cpu[top],pace[0].frames),cost_ms(pace[1].cpu[top],pace[1].frames));
            growth[top]=0.;
        }
        fprintf(out,"Graphics fence wait: %.3f -> %.3f ms; display wait: %.3f -> %.3f ms\n",
            cost_ms(pace[0].time[COST_GE],pace[0].frames),cost_ms(pace[1].time[COST_GE],pace[1].frames),
            cost_ms(pace[0].time[COST_DISPLAY],pace[0].frames),cost_ms(pace[1].time[COST_DISPLAY],pace[1].frames));
    }
    cost_section(out,"Player logic detail",cost_player_names,FPS_PLAYER_PHASES,t,offsetof(CostTotal,player),0);
    cost_section(out,"Prop rendering detail",cost_prop_names,FPS_PROP_PHASES,t,offsetof(CostTotal,props),0);
    cost_section(out,"Additional scopes within gameplay and rendering",cost_work_names,GRIND_TIMES,t,offsetof(CostTotal,work),0);
    cost_section(out,"Shadow preparation and submission on main thread",cost_shadow_names,FRAME_COST_SHADOWS,t,offsetof(CostTotal,shadow),0);
    cost_section(out,"Gang logic detail (ms per sampled frame, one in eight)",cost_gang_names,GANG_COST_PHASES,t,offsetof(CostTotal,gang),1);
    for(unsigned i=0;i<COST_COHORTS;i++) {
        fprintf(out,"gang_sample_frames=%u floor_calls=%llu cohort=%s\n",t[i].samples,
            (unsigned long long)t[i].calls[GANG_COST_FLOOR],i==COST_ALL?"all":i==COST_FAST?"fast":"slow");
    }
    if(t[0].mixer_frames)
        fprintf(out,"Audio mixer scheduled CPU ms/frame=%.3f over %u presentation intervals (kernel counter)\n",
            cost_ms(t[0].mixer_us,t[0].mixer_frames),t[0].mixer_frames);
    else fputs("Audio mixer scheduled CPU time unavailable (kernel thread counter).\n",out);
    fprintf(out,"ME visuals: queued signs=%u lifts=%u lights=%u late_passes=%u completed_worker_ticks=%llu\n",
        me_signs,me_lifts,me_lights,me_late,(unsigned long long)me_ticks);
    fputs("GE wait measures the tail at the fence. CPU phase wall times include preemption. Render and simulation work are charged to the actual elapsed "
          "swap interval, including simulation for the next image. Locations identify the displayed image. Player, prop, gang, shadow and mixer details overlap the parent rows. ME ticks are raw worker counts.\n",out);
    fputs("\nPer presented frame (times in microseconds)\nframe zone x y z interval ge_wait display_wait main_scopes floor_sample floor_us floor_calls",out);
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)fprintf(out," | %s",cost_cpu_names[i]);
    fputc('\n',out);
    for(unsigned i=0;i<n;i++){
        const CostFrame *r=&cost.ring[(first+i)%COST_HISTORY];
        unsigned sum=0;
        for(unsigned j=0;j<FPS_CPU_PHASES;j++)sum+=r->cpu[j];
        fprintf(out,"%u %d %.2f %.2f %.2f %u %u %u %u %u %u %u",r->frame,r->zone,
            (double)r->position[0],(double)r->position[1],(double)r->position[2],r->time[0],r->time[1],r->time[2],
            sum,r->gang_samples,r->gang[GANG_COST_FLOOR],r->calls[GANG_COST_FLOOR]);
        for(unsigned j=0;j<FPS_CPU_PHASES;j++)fprintf(out," %u",r->cpu[j]);
        fputc('\n',out);
    }
    unsigned cohort=t[COST_SLOW].frames ? COST_SLOW:COST_ALL;
    snprintf(cost.hud[0],sizeof cost.hud[0],"SAVED %03u  %.1f FPS  %.1f MS  %u/%u OVER 34 MS",slot,fps,ms,t[COST_SLOW].frames,n);
    snprintf(cost.hud[1],sizeof cost.hud[1],"MAIN %.1f  GE WAIT %.1f  DISPLAY %.1f MS",
        cost_ms(cost_cpu_total(t[0].cpu),n),cost_ms(t[0].time[1],n),cost_ms(t[0].time[2],n));
    snprintf(cost.hud[2],sizeof cost.hud[2],"%s: %s %.1f / %s %.1f MS",cohort==COST_SLOW?"SLOW":"TOP",
        cost_cpu_names[rank[0]],cost_ms(t[cohort].cpu[rank[0]],t[cohort].frames),
        cost_cpu_names[rank[1]],cost_ms(t[cohort].cpu[rank[1]],t[cohort].frames));
    if(t[0].samples)snprintf(cost.hud[3],sizeof cost.hud[3],"GANG FLOOR %.2f MS  %llu CHECKS / %u SAMPLED FRAMES",
        cost_ms(t[0].gang[GANG_COST_FLOOR],t[0].samples),(unsigned long long)t[0].calls[GANG_COST_FLOOR],t[0].samples);
    else snprintf(cost.hud[3],sizeof cost.hud[3],"GANG FLOOR  NO SAMPLED FRAMES");
}
void frame_cost_save(void)
{
    if(!cost.pending)return;
    char path[64],tmp[70];struct stat st;unsigned slot=1;
    int error=0;
    for(;!cost.sync_slot && slot<1000;slot++){
        snprintf(path,sizeof path,"data/log/framecost_%03u.txt",slot);
        if(stat(path,&st)<0){if(errno!=ENOENT)error=errno;break;}
    }
    if(slot==1000)error=ENOSPC;
    if(!error && !cost.sync_slot){
        snprintf(tmp,sizeof tmp,"%s.tmp",path);
        FILE *out=fopen(tmp,"wb");
        if(!out)error=errno;
        else {
            cost_report(out,slot);
            if(ferror(out))error=EIO;
            if(fclose(out) && !error)error=errno;
            if(!error && rename(tmp,path))error=errno;
            if(!error)cost.sync_slot=slot;
        }
    }
    if(cost.sync_slot) {
        char cwd[256];const char *drive=getcwd(cwd,sizeof cwd) && !strncmp(cwd,"ef0:",4) ? "ef0:":"ms0:";
        if(sceIoSync(drive,0)<0)error=EIO;
        else cost.sync_slot=0;
    }
    cost.pending=0;cost.failed=!!error;
    if(error){
        snprintf(cost.io_error,sizeof cost.io_error,"WRITE ERROR %d - TRIANGLE RETRIES THIS CAPTURE",error);
    }else{
        cost.hud_frames=120;frame_cost_break();
    }
}
