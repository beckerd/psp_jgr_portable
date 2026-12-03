/* The play HUD when a mission is cleared or failed, on the host: production
   trick_hud.h, hud_state.h, recruit_result.h and player_restart_score, with
   tables defined here (synthetic values, no original data). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "host_hud_tables.h"
#include "hud_state.h"
#include "trick_hud.h"

const char *TRICK_NAMES[7][30];
char HUD_DIGITS[11][3], TRICK_SUFFIX[16];
int TRICK_POINTS[20], TRICK_BONUS[16];

/* The result's tables in place of the production declarations, which assert
   the PSP's pointer ABI. Class flags: [2] health, [3] cans, [4] time. Class 4
   leaves the time state for its own closing state, as the sequencer has it. */
#define JGR_SOURCE_DATA_PTR_RESULT_HUD_TEXT_INC
#define JGR_SOURCE_DATA_MIXED_RECRUIT_RESULT_H__RESULT_FLAGS_0_INC
#define JGR_SOURCE_DATA_MIXED_RECRUIT_RESULT_H__CLASSES_0_INC
extern const char *RESULT_TEXT[4],*RESULT_NAMES[2][15];
extern char RESULT_DIGITS[11][3];
extern unsigned RESULT_VOICE_DELAY[2][16];
unsigned char RESULT_FLAGS[6][9]={
    [0]={[2]=1,[3]=1,[4]=1},
    [1]={0},
    [2]={[4]=1},
    [3]={[2]=1,[3]=1},
    [4]={[2]=1,[4]=1},
    [5]={[3]=1},
};
unsigned char classes[10]={0,1,2,3,4,5,0,1,2,3};
#include "recruit_result.h"

/* The health display's own clock is not under test. */
void health_hud_tick(HealthHud *h,int current,int threshold,int result_mode)
{(void)threshold;(void)result_mode;h->target=h->displayed=current;}

/* The fields player_restart_score touches. */
typedef struct {
    TrickHud trick_hud;
    int combo,chain,score_add,turn_delay;
    float grind_dist;
} Player;
#include "restart.inc"

enum { PLAY=HUD_HIDE_HEALTH|HUD_HIDE_SCORE|HUD_HIDE_TIME|HUD_HIDE_CANS };

static float sine(int angle) { return sinf((float)angle*(3.14159265358979f/32768.f)); }
static int live(const TrickHud *h)
{
    int n=0;
    for(int i=0;i<15;i++)n+=h->task[i].type!=0;
    return n;
}
static int pending(const TrickHud *h)
{
    int score=0;
    for(int i=0;i<15;i++)if(h->task[i].type==2)score+=h->task[i].value*h->task[i].kind;
    return score;
}
static void tables(void)
{
    for(int k=0;k<7;k++)for(int i=0;i<30;i++)TRICK_NAMES[k][i]="NAME";
    for(int i=0;i<20;i++)TRICK_POINTS[i]=10+i;
    for(int i=0;i<16;i++)TRICK_BONUS[i]=i<2 ? 0:100*i;
}

static void trick_labels(void)
{
    TrickHud h;int combo=0;float distance=5;

    /* Two tricks and the end of their combo: two numbers, the bonus
       number and the "N TRICKS" line start left of the screen and slide in.
       Both names are marked by then and leave at the walker's next visit. */
    memset(&h,0,sizeof h);
    trick_hud_event(&h,&combo,&distance,0,2,3);
    trick_hud_event(&h,&combo,&distance,0,3,4);
    assert(combo==2 && distance==0);
    trick_hud_finish(&h,&combo,&distance);
    assert(combo==0 && live(&h)==6);
    int expected=TRICK_POINTS[0]*3+TRICK_POINTS[1]*6+TRICK_BONUS[2];
    assert(pending(&h)==expected);
    int earned=0;
    for(int tick=0;tick<6;tick++)earned+=trick_hud_tick(&h,sine);
    assert(!earned && live(&h)==4);
    const TrickTask *line=NULL;
    for(int i=0;i<15;i++)if(h.task[i].type==3)line=h.task+i;
    assert(line && line->phase==0 && line->x>-200 && line->x<100);

    /* Left alone, the same tasks finish their slide at x 100, hold and pay
       each number once. */
    TrickHud natural=h;int paid=0,rested=0;
    for(int tick=0;tick<120;tick++){
        paid+=trick_hud_tick(&natural,sine);
        for(int i=0;i<15;i++)if(natural.task[i].type==3 && natural.task[i].phase==1){assert(natural.task[i].x==100);rested=1;}
    }
    assert(rested && paid==expected && !live(&natural));

    /* Mission clear or failure in the middle of the slide: nothing stays
       on screen, and the numbers pay exactly what they would have paid. */
    assert(trick_hud_close(&h)==expected);
    assert(h.closed && !live(&h));
    assert(!trick_hud_close(&h));
    for(int tick=0;tick<40;tick++)assert(!trick_hud_tick(&h,sine) && !live(&h));

    /* Without the HUD parent a trick still counts in the combo, but makes
       no label and no number; the end of the combo makes no bonus. */
    trick_hud_event(&h,&combo,&distance,1,0,2);
    trick_hud_event(&h,&combo,&distance,0,5,2);
    assert(combo==1 && !live(&h));
    combo=4;distance=7;
    trick_hud_finish(&h,&combo,&distance);
    assert(combo==0 && distance==0 && !live(&h));
    assert(!trick_hud_tick(&h,sine));

    /* The next attempt or mission starts with nothing of the last one. */
    Player p;memset(&p,0,sizeof p);
    p.trick_hud.blocked=1;
    trick_hud_close(&p.trick_hud);
    p.combo=3;p.chain=2;p.score_add=50;p.grind_dist=9;p.turn_delay=4;
    player_restart_score(&p);
    assert(p.trick_hud.blocked && !p.trick_hud.closed && !live(&p.trick_hud));
    assert(!p.combo && !p.chain && !p.score_add && !p.turn_delay && p.grind_dist==0);
    p.trick_hud.blocked=0;
    trick_hud_event(&p.trick_hud,&p.combo,&p.grind_dist,0,2,3);
    assert(p.combo==1 && live(&p.trick_hud)==2 && pending(&p.trick_hud)==TRICK_POINTS[0]*3);
}

static void play_displays(void)
{
    /* While the mission runs or exits, its own flags alone decide. */
    assert(hud_outcome_flags(0,0,0)==0 && hud_outcome_flags(0,3,0)==0);
    assert(hud_outcome_flags(HUD_HIDE_SCORE|0x8000,0,PLAY)==(HUD_HIDE_SCORE|0x8000));
    /* A failure leaves no play display; a clear none that the result has
       not made, and never the score line. */
    assert(hud_outcome_flags(0,2,0)==PLAY && hud_outcome_flags(0x8000,2,0)==(PLAY|0x8000));
    assert(hud_outcome_flags(0,1,0)==PLAY);
    assert(hud_outcome_flags(0,1,HUD_HIDE_TIME)==(PLAY&~HUD_HIDE_TIME));
    assert(hud_outcome_flags(0,1,PLAY)==HUD_HIDE_SCORE);
    /* What the mission hides stays hidden in its result. */
    assert(hud_outcome_flags(HUD_HIDE_TIME,1,HUD_HIDE_TIME|HUD_HIDE_HEALTH)==(HUD_HIDE_TIME|HUD_HIDE_SCORE|HUD_HIDE_CANS));
}

/* Runs one result to the end of its tally. Returns the displays it made
   and, in order[], the display made first, second and third. */
static unsigned result_displays(int kind,unsigned order[3],int *health_mode,int *closing_phase)
{
    RecruitResult r;HealthHud h;unsigned seen=0;int n=0;
    memset(&h,0,sizeof h);memset(order,0,3*sizeof *order);
    result_hud_start(&r,kind,100,50,100,900,1800,7);
    assert(r.active && !r.displays && r.class_id==classes[kind]);
    for(int tick=0;tick<60;tick++){
        /* Nothing comes back while the screen dims. */
        if(r.phase==0 || r.phase==3 || r.phase==4)assert(!r.displays && hud_outcome_flags(0,1,r.displays)==PLAY && !h.mode);
        recruit_result_step(&r,0,0);recruit_result_hud_tick(&r,&h,10);
        unsigned made=(unsigned)r.displays&~seen;
        if(made){assert(n<3 && !(made&(made-1)));order[n++]=made;seen|=made;}
        assert(!(r.displays&HUD_HIDE_SCORE));
        assert(h.mode==((r.displays&HUD_HIDE_HEALTH) ? 1:0));
    }
    assert(r.phase==0xc || r.phase==0xd);
    *health_mode=h.mode;*closing_phase=r.phase;
    return (unsigned)r.displays;
}

static void result_makes_its_own(void)
{
    unsigned order[3];int mode,phase;
    /* Every bonus: timer, then health in the result's mode, then cans. */
    assert(result_displays(0,order,&mode,&phase)==(HUD_HIDE_TIME|HUD_HIDE_HEALTH|HUD_HIDE_CANS));
    assert(order[0]==HUD_HIDE_TIME && order[1]==HUD_HIDE_HEALTH && order[2]==HUD_HIDE_CANS && mode==1 && phase==0xc);
    /* A class without bonuses shows none of the play displays again. */
    assert(result_displays(1,order,&mode,&phase)==0 && !mode && phase==0xc);
    assert(result_displays(2,order,&mode,&phase)==HUD_HIDE_TIME && !mode);
    assert(result_displays(3,order,&mode,&phase)==(HUD_HIDE_HEALTH|HUD_HIDE_CANS) && mode==1);
    assert(order[0]==HUD_HIDE_HEALTH && order[1]==HUD_HIDE_CANS);
    /* Class 4 never reaches the health state, whatever its flag says. */
    assert(result_displays(4,order,&mode,&phase)==HUD_HIDE_TIME && !mode && phase==0xd);
    assert(result_displays(5,order,&mode,&phase)==HUD_HIDE_CANS && !mode);
}

int main(void)
{
    tables();
    trick_labels();
    play_displays();
    result_makes_its_own();
    puts("play HUD: labels closed mid-slide with their awards, displays gone, result's own made by class");
    return 0;
}
