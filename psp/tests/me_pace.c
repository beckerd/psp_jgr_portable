/* The sleeping wait's two rules (me_pace.h) on made-up job lengths: a wait
   played against a clock that only moves when the waiting thread sleeps. */
#include <assert.h>
#include <stdio.h>
#include "me_pace.h"

static unsigned looks,slept_most;
/* One wait as me_wait_paced does it; returns the time it took. */
static unsigned wait_for(unsigned job_us,unsigned *expected)
{
    unsigned now=0,ahead=me_pace_ahead(*expected);int looked=0;
    if(ahead){now+=ahead;if(ahead>slept_most)slept_most=ahead;}
    while(now<job_us){now+=200;looks++;looked=1;}
    *expected=me_pace_next(*expected,ahead,looked,now);
    return now;
}
int main(void)
{
    /* Nothing known, or a job over within three looks: no sleep. */
    assert(me_pace_ahead(0)==0 && me_pace_ahead(600)==0 && me_pace_ahead(601)==301);
    assert(me_pace_ahead(5000)==4700 && me_pace_ahead(12300)==12000 && me_pace_ahead(12301)==12000 && me_pace_ahead(4000000000u)==12000);
    assert(me_pace_next(5000,4700,1,5100)==5100 && me_pace_next(5000,4700,0,4700)==3750 && me_pace_next(500,0,0,37)==37);

    /* A steady job: the first wait looks all the way, the next ones sleep
       and look once or twice, and none ends later than a look after the job. */
    unsigned expected=0;looks=0;
    assert(wait_for(8600,&expected)==8600 && looks==43 && expected==8600);
    for(int block=0;block<50;block++) {
        looks=0;unsigned took=wait_for(8600,&expected);
        assert(looks>=1 && looks<=2 && took>=8600 && took<8800);
    }
    /* The job gets short: the sleep outlasts it for a few blocks, by less
       each time, and never by more than the long job took. */
    unsigned late_most=0,blocks=0;
    for(;;blocks++) {
        looks=0;unsigned took=wait_for(1900,&expected);
        if(took-1900>late_most)late_most=took-1900;
        if(looks)break;
        assert(blocks<8);
    }
    assert(late_most<=8600-1900 && expected>=1900 && expected<2100);
    for(int block=0;block<50;block++){looks=0;unsigned took=wait_for(1900,&expected);assert(looks>=1 && looks<=2 && took<2100);}
    /* The job gets long: one block of looks, then the sleep again. */
    looks=0;assert(wait_for(8600,&expected)<8800 && looks>=30 && looks<=36);
    looks=0;wait_for(8600,&expected);assert(looks<=2);
    /* A job that never ended (the caller's 18 ms limit): the next sleep is
       the longest allowed, and a job of any length is still looked at. */
    expected=18000;slept_most=0;looks=0;
    assert(wait_for(300,&expected)==12000 && slept_most==12000 && looks==0 && expected==13500);
    /* Jobs that jitter around a length: few looks on average. */
    unsigned state=7,total=0;expected=0;
    for(int block=0;block<1000;block++) {
        state=state*1664525u+1013904223u;looks=0;
        wait_for(8000+(state>>16)%1200u,&expected);total+=looks;
    }
    assert(total<6000); /* under six a block where the plain wait has forty */
    /* Short jobs are waited for exactly as before. */
    expected=0;looks=0;wait_for(450,&expected);assert(looks==3 && expected==600);
    looks=0;wait_for(450,&expected);assert(looks==3 && me_pace_ahead(expected)==0);
    puts("me pace: ok");
    return 0;
}
