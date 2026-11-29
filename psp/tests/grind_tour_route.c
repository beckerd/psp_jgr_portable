/* Exercise the public tour callbacks in the game's present-before-submit
   order. Deliberately send stale and duplicate observations at each stop. */
#define JGR_GRIND_TOUR 1
#define JGR_FPS_LOGGING 1
#define JGR_GRIND_FRAME_COST 1
#define JGR_GRIND_FOCUS 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
#include <stdlib.h>
#include "grind_tour.c"

static unsigned filter;
void grind_tour_set_filter(unsigned mode){filter=mode;}
const char *crash_build_id(void){return "tour-host-regression";}
static const char *const expected_names[]={"normal","glass_off","windows_off","far_off","normal","far_off","windows_off","glass_off","normal"};
static unsigned expected_modes[]={0,1,2,3,0,3,2,1,0};
static const float origin[]={1.25f,7,-3};

static unsigned read_uint(const char *line,const char *field)
{const char *p=strstr(line,field);assert(p);return (unsigned)strtoul(p+strlen(field),NULL,10);}
static double read_number(const char *line,const char *field)
{const char *p=strstr(line,field);assert(p);return strtod(p+strlen(field),NULL);}
static void check_complete(void)
{
    FILE *f=fopen("data/log/grindroute_001.txt","r");assert(f);
    char line[2048],mode[32],names[24][64];unsigned views_seen=0,blocks=0,step=0,first=0,returned=0,ended=0;
    while(fgets(line,sizeof line,f)) {
        if(!strncmp(line,"VIEW ",5)) {
            assert(views_seen<24 && (!views_seen || step==9));step=0;
            unsigned ordinal;assert(sscanf(line,"VIEW index=%u name=%63s",&ordinal,names[views_seen])==2 && ordinal==views_seen+1);
            for(unsigned i=0;i<views_seen;i++)assert(strcmp(names[views_seen],names[i]));
            views_seen++;
        } else if(!strncmp(line,"BLOCK ",6)) {
            unsigned ordinal;assert(views_seen && step<9);
            assert(sscanf(line,"BLOCK index=%u mode=%31s",&ordinal,mode)==2 && ordinal==step+1 && !strcmp(mode,expected_names[step]));
            first+=32;
            assert(read_uint(line," samples=")==24 && read_uint(line," first=")==first-23 && read_uint(line," last=")==first);
            assert(read_number(line," frame_ms=")==40 && read_number(line," fps=")==25 &&
                read_number(line," city_tri=")==110+expected_modes[step] &&
                read_number(line," far_tri=")==(expected_modes[step]==3 ? 0:20) &&
                read_uint(line," refresh2=")==24 && read_uint(line," floor_samples=")==3 &&
                read_number(line," floor_sample_ms=")==1.25);
            blocks++;step++;
        } else if(!strncmp(line,"RETURN ",7)) {
            assert(strstr(line,"restored=1 zone=10 player=1.250,7.000,-3.000"));returned++;
        } else if(!strncmp(line,"END ",4)) {
            assert(strstr(line,"status=complete") && read_uint(line," blocks=")==216 && read_uint(line," samples=")==5184);ended++;
        }
    }
    assert(!fclose(f) && views_seen==24 && step==9 && blocks==216 && returned==1 && ended==1);
}
int main(void)
{
    assert(!mkdir("data",0777) && !mkdir("data/log",0777));
    unsigned frame=0;grind_tour_start(origin,10);
    for(unsigned stop=0;stop<24;stop++) {
        const GrindTourView *view=grind_tour_view();assert(view);
        for(unsigned block=0;block<9;block++)for(unsigned n=0;n<32;n++) {
            assert(grind_tour_view()==view && !grind_tour_needs_save());
            grind_tour_submit(++frame);assert(filter==expected_modes[block]);
            GrindTourSample s={.frame=frame-1,.elapsed=99999};grind_tour_sample(&s);
            s=(GrindTourSample){.frame=frame,.elapsed=n<8 ? 99999:40000,.city_tri=110+filter,
                .far_tri=filter==3 ? 0:20,.refreshes=2,.floor_samples=n%8==0,.floor=n%8==0 ? 1250:0};
            grind_tour_sample(&s);grind_tour_sample(&s);
            grind_tour_advance();
        }
    }
    assert(grind_tour_needs_save() && !grind_tour_view());
    grind_tour_submit(++frame);assert(!filter);
    sync_fail=1;grind_tour_save(origin,10,1);
    assert(!grind_tour_needs_save() && grind_tour_retry());
    sync_fail=0;grind_tour_save(origin,10,1);
    assert(!grind_tour_needs_save() && !grind_tour_retry());check_complete();
    assert(access("data/log/grindroute_002.txt",F_OK)!=0);

    grind_tour_start(origin,10);
    for(unsigned n=0;n<121;n++)grind_tour_submit(++frame);
    assert(grind_tour_needs_save() && !grind_tour_view());
    grind_tour_submit(++frame);assert(!filter);
    grind_tour_save(origin,10,1);
    FILE *f=fopen("data/log/grindroute_002.txt","r");assert(f);char line[512];unsigned matched=0;
    while(fgets(line,sizeof line,f))matched+=strstr(line,"END status=presentation_timeout blocks=0 samples=0")!=NULL;
    assert(!fclose(f) && matched==1);

    grind_tour_start(origin,10);
    for(unsigned n=0;n<42;n++){
        grind_tour_submit(++frame);
        GrindTourSample s={.frame=frame,.elapsed=33333,.refreshes=2};
        grind_tour_sample(&s);grind_tour_advance();
    }
    assert(filter==1);grind_tour_stop("cancelled");grind_tour_advance();grind_tour_submit(++frame);
    assert(!filter && !grind_tour_view() && grind_tour_needs_save());grind_tour_save(origin,10,1);
    f=fopen("data/log/grindroute_003.txt","r");assert(f);matched=0;
    while(fgets(line,sizeof line,f))matched+=strstr(line,"END status=cancelled blocks=1 samples=26")!=NULL;
    assert(!fclose(f) && matched==1);
}
