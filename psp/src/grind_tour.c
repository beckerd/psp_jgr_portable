/* Fixed camera A/B measurements from Grind Square hardware captures. */
#include "grind_tour.h"
#if JGR_GRIND_TOUR
#include "crash.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pspiofilemgr.h>

static const GrindTourView views[]={
    {"spawn-001","same_pose_savings020",10,{-37.0913f,0,269.8291f},{-42.5146f,18,240.3234f},.1800002f,.9792961f},
    {"street-002","reconstructed_spawn_approach",55,{-23.94f,0,287.33f},{-41.97f,18,263.35f},.5984f,.7958f},
    {"roof-003","translated_frame1654",41,{180.69f,265,456.99f},{196.20f,283,431.20f},-.5684f,.8175f},
    {"roof-004","translated_frame1654",41,{189.56f,265,445.76f},{205.07f,283,419.97f},-.5684f,.8175f},
    {"roof-005","translated_frame1654",41,{187.68f,265,447.52f},{203.19f,283,421.73f},-.5684f,.8175f},
    {"street-006","reconstructed_toward_zone43",37,{159.41f,1,308.09f},{161.21f,19,278.14f},-.0598f,.9939f},
    {"crossing-007","frame2673",39,{75.59f,285.65f,222.30f},{92.65f,310.51f,257.20f},-.4100f,-.8385f},
    {"roof-008","frame2823",58,{-21.82f,265,28.79f},{-18.99f,283,-1.08f},-.0941f,.9912f},
    {"reference-30fps","frame2324",43,{207.65f,15.05f,522.97f},{163.76f,33.07f,537.11f},.9436f,-.3177f},
    {"roof-east","frame1654",41,{192.39f,265,451.15f},{207.90f,283,425.36f},-.5684f,.8175f},
    {"roof-west","frame1724",41,{185.72f,265,412.56f},{211.49f,283,453.94f},-.4765f,-.8743f},
    {"roof-ad-013","savings013",58,{34.9851f,265,-71.3969f},{9.0283f,283,-56.3554f},.8615061f,-.4992278f},
    {"roof-ad-015","savings015",58,{42.4876f,265,-79.3206f},{7.8604f,283,-53.8264f},.80182397f,-.59033847f},
    {"roof-ad-019","savings019",59,{-53.4923f,265,67.6972f},{-35.1946f,283,28.7845f},-.4236981f,.9010555f},
    {"roof-ad-022","savings022",58,{-27.1314f,265,12.3023f},{-40.3131f,283,-14.6466f},.43750268f,.8944341f},
    {"route-2223","frame2223",43,{144.58f,-0.00f,554.60f},{181.63f,18.00f,532.77f},-0.8579f,0.5055f},
    {"route-2291","frame2291",43,{179.20f,16.70f,542.50f},{132.64f,18.00f,542.79f},0.9990f,0.0336f},
    {"route-2410","frame2410",43,{210.50f,88.47f,532.88f},{167.94f,99.96f,535.99f},0.9931f,-0.0725f},
    {"route-2425","frame2425",43,{210.50f,119.85f,532.88f},{167.94f,130.72f,535.99f},0.9931f,-0.0725f},
    {"route-2529","frame2529",45,{211.29f,270.38f,532.90f},{168.01f,288.35f,535.98f},0.9932f,-0.0712f},
    {"route-2548","frame2548",44,{222.43f,270.00f,528.97f},{177.99f,288.14f,535.55f},0.9916f,-0.0899f},
    {"route-2635","frame2635",41,{146.43f,290.51f,376.51f},{164.68f,293.06f,427.34f},-0.3326f,-0.9391f},
    {"route-2719","frame2719",58,{8.88f,289.93f,85.93f},{24.41f,318.46f,117.67f},-0.4022f,-0.8222f},
    {"route-2778","frame2778",59,{-28.37f,265.00f,18.12f},{-48.25f,283.00f,-4.34f},0.6601f,0.7455f},
};
static const unsigned modes[]={
#if JGR_GRIND_TEXTURE_TOUR
    GRIND_TOUR_NORMAL,GRIND_TOUR_FLAT_BUILDINGS,GRIND_TOUR_FLAT_FAR_BUILDINGS,
    GRIND_TOUR_FLAT_FAR_OPAQUE,GRIND_TOUR_FLAT_FAR_ALPHA,GRIND_TOUR_NORMAL,
    GRIND_TOUR_FLAT_FAR_ALPHA,GRIND_TOUR_FLAT_FAR_OPAQUE,GRIND_TOUR_FLAT_FAR_BUILDINGS,
    GRIND_TOUR_FLAT_BUILDINGS,GRIND_TOUR_NORMAL
#else
    GRIND_TOUR_NORMAL,GRIND_TOUR_NO_GLASS,GRIND_TOUR_NO_WINDOWS,GRIND_TOUR_NO_FAR,
    GRIND_TOUR_NORMAL,GRIND_TOUR_NO_FAR,GRIND_TOUR_NO_WINDOWS,GRIND_TOUR_NO_GLASS,GRIND_TOUR_NORMAL
#endif
};
enum { VIEWS=sizeof views/sizeof *views, BLOCKS=sizeof modes/sizeof *modes, WARMUP=8, SAMPLES=24 };

#if JGR_GRIND_TEXTURE_TOUR
/* Coverage from the captured views selects the large facades in each sweep.
   Include both window materials at the street stop where they affected pacing. */
static const struct {
    unsigned view,slots[8];
} detail_views[]={
    {7,{21,22,23,39,34,44,11,42}},
    {9,{21,22,23,39,34,6,42,26}},
    {5,{23,22,39,34,44,26,42,6}}
};
enum { SLOTS=sizeof detail_views[0].slots/sizeof detail_views[0].slots[0], SLOT_BLOCKS=2*SLOTS+3,
       DETAIL_STOPS=sizeof detail_views/sizeof *detail_views, STOPS=VIEWS+DETAIL_STOPS,
       TOTAL_BLOCKS=VIEWS*BLOCKS+DETAIL_STOPS*SLOT_BLOCKS };
#define TOUR_LOG_PREFIX "grindtex"
#define TOUR_HUD_FILE "GRINDTEX"
#define TOUR_PROMPT "TRIANGLE  TEST BUILDING TEXTURES"
static const char *const mode_names[]={
    [GRIND_TOUR_NORMAL]="normal",
    [GRIND_TOUR_FLAT_BUILDINGS]="buildings_flat",
    [GRIND_TOUR_FLAT_FAR_BUILDINGS]="far_buildings_flat",
    [GRIND_TOUR_FLAT_FAR_OPAQUE]="far_opaque_flat",
    [GRIND_TOUR_FLAT_FAR_ALPHA]="far_alpha_flat"
};
static const GrindTourView *view_at(unsigned stop)
{
    if(stop>=VIEWS)return &views[detail_views[stop-VIEWS].view];
    /* Put the camera with the reproduced 20 FPS slowdown first. */
    if(stop==0)return &views[7];
    if(stop==7)return &views[0];
    return &views[stop];
}
static unsigned block_count(unsigned stop){return stop<VIEWS ? BLOCKS:SLOT_BLOCKS;}
static unsigned row_start(unsigned stop)
{return stop<VIEWS ? stop*BLOCKS : VIEWS*BLOCKS+(stop-VIEWS)*SLOT_BLOCKS;}
static unsigned block_mode(unsigned stop,unsigned block)
{
    if(stop<VIEWS)return modes[block];
    if(block==0 || block==SLOTS+1 || block==SLOT_BLOCKS-1)return GRIND_TOUR_NORMAL;
    unsigned index=block<=SLOTS ? block-1 : SLOT_BLOCKS-2-block;
    return GRIND_TOUR_FLAT_FAR_TEXTURE_BASE+detail_views[stop-VIEWS].slots[index];
}
static const char *mode_name(unsigned mode,char label[24])
{
    if(mode<GRIND_TOUR_FLAT_FAR_TEXTURE_BASE)return mode_names[mode];
    snprintf(label,24,"texture_%u",mode-GRIND_TOUR_FLAT_FAR_TEXTURE_BASE);
    return label;
}
#else
enum { STOPS=VIEWS, TOTAL_BLOCKS=STOPS*BLOCKS };
#define TOUR_LOG_PREFIX "grindroute"
#define TOUR_HUD_FILE "GRINDROUTE"
#define TOUR_PROMPT "TRIANGLE  RUN GRIND SQUARE ROUTE"
static const char *const mode_names[]={"normal","glass_off","windows_off","far_off"};
static const GrindTourView *view_at(unsigned stop){return &views[stop];}
static unsigned block_count(unsigned stop){(void)stop;return BLOCKS;}
static unsigned row_start(unsigned stop){return stop*BLOCKS;}
static unsigned block_mode(unsigned stop,unsigned block){(void)stop;return modes[block];}
static const char *mode_name(unsigned mode,char label[24]){(void)label;return mode_names[mode];}
#endif
typedef struct {
    unsigned n,first,last,refresh[5],longest;
    unsigned elapsed,ge_wait,display_wait,retire,cpu,player,gangs,floor,floor_samples,city_prep,city_draw,props,actors,city_tri,far_tri,sign_tri;
} Block;
static struct {
    Block rows[TOTAL_BLOCKS];
    unsigned stop,block,age,running,advance,ticket,ticket_frame,missed,pending,failed,sync_slot;
    const char *reason;
    float origin[3],returned[3];int origin_zone,return_zone,restored,have_return;
    char hud[80];
} tour;
typedef char TourMemoryBudget[(sizeof tour+2048<=GRIND_TOUR_BYTES)?1:-1];

static void update_hud(void)
{
    char label[24];
    snprintf(tour.hud,sizeof tour.hud,"VIEW %u/%u  TEST %u/%u  %s  TRIANGLE STOPS",
        tour.stop+1,(unsigned)STOPS,tour.block+1,block_count(tour.stop),mode_name(block_mode(tour.stop,tour.block),label));
}
const char *grind_tour_hud(void){return tour.hud[0] ? tour.hud:TOUR_PROMPT;}
const GrindTourView *grind_tour_view(void){return tour.running ? view_at(tour.stop):NULL;}
void grind_tour_start(const float position[3],int zone)
{
    memset(&tour,0,sizeof tour);
    memcpy(tour.origin,position,sizeof tour.origin);tour.origin_zone=zone;
    tour.running=1;update_hud();
}
void grind_tour_stop(const char *reason)
{
    if(!tour.running)return;
    tour.reason=reason;tour.running=tour.ticket=0;tour.pending=1;
}
void grind_tour_advance(void)
{
    if(!tour.running || !tour.advance)return;
    tour.advance=0;tour.age=0;tour.ticket=0;
    if(++tour.block==block_count(tour.stop)){tour.block=0;if(++tour.stop==STOPS){grind_tour_stop("complete");return;}}
    update_hud();
}
void grind_tour_submit(unsigned frame)
{
    grind_tour_set_filter(tour.running ? block_mode(tour.stop,tour.block):GRIND_TOUR_NORMAL);
    if(!tour.running || tour.advance)return;
    if(++tour.missed>120){grind_tour_stop("presentation_timeout");return;}
    tour.ticket_frame=frame;tour.ticket=1;
}
void grind_tour_sample(const GrindTourSample *s)
{
    if(!tour.ticket || !tour.running || tour.advance || s->frame!=tour.ticket_frame)return;
    tour.ticket=0;tour.missed=0;
    if(++tour.age<=WARMUP)return;
    Block *b=&tour.rows[row_start(tour.stop)+tour.block];
    if(!b->n)b->first=s->frame;
    b->last=s->frame;b->n++;
    if(s->elapsed>b->longest)b->longest=s->elapsed;
    b->refresh[s->refreshes<4 ? s->refreshes:4]++;
#define ADD(field) b->field+=s->field
    ADD(elapsed);ADD(ge_wait);ADD(display_wait);ADD(retire);ADD(cpu);ADD(player);ADD(gangs);ADD(floor);ADD(floor_samples);
    ADD(city_prep);ADD(city_draw);ADD(props);ADD(actors);ADD(city_tri);ADD(far_tri);ADD(sign_tri);
#undef ADD
    if(b->n==SAMPLES)tour.advance=1;
}
int grind_tour_needs_save(void){return tour.pending;}
int grind_tour_retry(void){if(!tour.failed)return 0;tour.pending=1;return 1;}

static void write_report(FILE *out)
{
#if JGR_GRIND_TEXTURE_TOUR
    fprintf(out,"JGR_GRIND_TEXTURE_ROUTE version=1 build=%s mission=S6M01 stops=%u broad_views=%u blocks_per_broad=%u detail_views=%u blocks_per_detail=%u warmup=%u samples=%u\n",
        crash_build_id(),(unsigned)STOPS,(unsigned)VIEWS,(unsigned)BLOCKS,(unsigned)DETAIL_STOPS,(unsigned)SLOT_BLOCKS,WARMUP,SAMPLES);
#else
    fprintf(out,"JGR_GRIND_ROUTE version=1 build=%s mission=S6M01 stops=%u blocks_per_stop=%u warmup=%u samples=%u\n",
        crash_build_id(),(unsigned)STOPS,(unsigned)BLOCKS,WARMUP,SAMPLES);
#endif
    fprintf(out,"ORIGIN zone=%d player=%.3f,%.3f,%.3f\n",tour.origin_zone,tour.origin[0],tour.origin[1],tour.origin[2]);
    unsigned completed=0,total=0;
    for(unsigned i=0;i<STOPS;i++){
        if(!tour.rows[row_start(i)].n)break;
        const GrindTourView *v=view_at(i);
        fprintf(out,"VIEW index=%u name=%s zone=%d player=%.4f,%.4f,%.4f eye=%.4f,%.4f,%.4f forward_xz=%.7f,%.7f camera=%s\n",
            i+1,v->name,v->zone,v->position[0],v->position[1],v->position[2],v->eye[0],v->eye[1],v->eye[2],v->forward_x,v->forward_z,v->camera_source);
        for(unsigned j=0;j<block_count(i);j++){
            char label[24];
            const Block *b=&tour.rows[row_start(i)+j];if(!b->n)break;
            total+=b->n;completed+=b->n==SAMPLES;
            double ms=.001/b->n;
            fprintf(out,"BLOCK index=%u mode=%s samples=%u first=%u last=%u fps=%.2f frame_ms=%.3f max_ms=%.3f ge_wait_ms=%.3f display_wait_ms=%.3f retire_ms=%.3f cpu_ms=%.3f player_ms=%.3f gang_ms=%.3f floor_sample_ms=%.3f floor_samples=%u city_prep_ms=%.3f city_draw_ms=%.3f props_ms=%.3f actors_ms=%.3f city_tri=%.2f far_tri=%.2f sign_tri=%.2f refresh_unknown=%u refresh1=%u refresh2=%u refresh3=%u refresh4plus=%u\n",
                j+1,mode_name(block_mode(i,j),label),b->n,b->first,b->last,(1e6*b->n)/b->elapsed,b->elapsed*ms,b->longest*.001,
                b->ge_wait*ms,b->display_wait*ms,b->retire*ms,b->cpu*ms,b->player*ms,b->gangs*ms,b->floor_samples ? .001*b->floor/b->floor_samples : 0.,b->floor_samples,
                b->city_prep*ms,b->city_draw*ms,b->props*ms,b->actors*ms,(double)b->city_tri/b->n,
                (double)b->far_tri/b->n,(double)b->sign_tri/b->n,b->refresh[0],b->refresh[1],b->refresh[2],b->refresh[3],b->refresh[4]);
        }
    }
    fprintf(out,"RETURN restored=%d zone=%d player=%.3f,%.3f,%.3f\nEND status=%s blocks=%u samples=%u\n",
        tour.restored,tour.return_zone,tour.returned[0],tour.returned[1],tour.returned[2],tour.reason,completed,total);
}
void grind_tour_save(const float position[3],int zone,int restored)
{
    if(!tour.pending)return;
    if(!tour.have_return){tour.have_return=1;tour.restored=restored;tour.return_zone=zone;memcpy(tour.returned,position,sizeof tour.returned);}
    int error=0;unsigned slot=tour.sync_slot;char path[64],tmp[72];struct stat st;
    if(!slot){
        for(slot=1;slot<1000;slot++){
            snprintf(path,sizeof path,"data/log/" TOUR_LOG_PREFIX "_%03u.txt",slot);
            if(stat(path,&st)<0){if(errno!=ENOENT)error=errno;break;}
        }
        if(slot==1000)error=ENOSPC;
        if(!error){
            snprintf(tmp,sizeof tmp,"%s.tmp",path);FILE *out=fopen(tmp,"wb");
            if(!out)error=errno;
            else {
                write_report(out);if(ferror(out))error=EIO;
                if(fclose(out) && !error)error=errno;
                if(!error && rename(tmp,path))error=errno;
                if(!error)tour.sync_slot=slot;
            }
        }
    }
    if(!error && tour.sync_slot){
        char cwd[256];const char *drive=getcwd(cwd,sizeof cwd) && !strncmp(cwd,"ef0:",4) ? "ef0:":"ms0:";
        if(sceIoSync(drive,0)<0)error=EIO;else tour.sync_slot=0;
    }
    tour.pending=0;tour.failed=!!error;
    if(error)snprintf(tour.hud,sizeof tour.hud,"WRITE ERROR %d  TRIANGLE RETRIES SAVE",error);
    else snprintf(tour.hud,sizeof tour.hud,"%s  " TOUR_HUD_FILE "_%03u.TXT  TRIANGLE TO RUN",tour.reason,slot);
}
#endif
