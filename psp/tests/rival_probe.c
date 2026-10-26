#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#define JGR_RIVAL_TEST 1
#define JGR_RENDER_ISOLATION 1
#define JGR_CITY_SUBMISSION 1
#define JGR_VIEW_CAPTURE 1
#define JGR_FPS_LOGGING 1
#define JGR_TEST_GE_SUBMIT 1
#define JGR_GE_SUBMIT_H
#include "../src/rival_probe.c"
static unsigned commands,sdk_calls,sdk_draws,primitives,zero_primitives;
static const unsigned real_list[]={0x04000003u,0x0b000000u};
static void sceGuSendCommandi(unsigned op,unsigned value)
{commands++;if(op==4){primitives++;zero_primitives+=!(value&65535);}}
static int sceGuCallList(const void *p)
{assert(p==real_list || (*(const unsigned *)p==0x0b000000u && !((uintptr_t)p&63)));sdk_calls++;return 0;}
static void sceGuDrawArray(int p,int f,int n,const void *i,const void *v)
{assert(p==3 && f==7 && (n==0 || n==12) && !i && v);sdk_draws++;primitives++;zero_primitives+=!n;}
void ge_submit_draw(int,int,int,const void *,const void *);
#include "../src/ge_submit.c"
int main(void)
{
    for(unsigned off=0;off<2;off++) {
        rival_probe_select(off ? ISO_RIVAL_COMMANDS:0);ge_submit_reset();
        unsigned first_commands=commands,first_calls=sdk_calls,first_draws=sdk_draws,first_zero=zero_primitives;
        assert(rival_probe_call(real_list)==real_list); /* player / native peds */
        rival_probe_begin(7,0,18,23);
        const void *selected=rival_probe_call(real_list);
        assert(off ? selected!=real_list && *(const unsigned *)selected==0x0b000000u:selected==real_list);
        for(unsigned i=0;i<64;i++)ge_submit_call(real_list);
        rival_probe_packet(100,2,36,12);rival_probe_end(1);
        assert(rival_probe_call(real_list)==real_list);
        rival_probe_begin(8,0,19,24);
        for(unsigned i=0;i<64;i++)ge_submit_draw(3,7,12,NULL,(void *)0x8000);
        rival_probe_end(0);
        assert(rival_probe_draw(12)==12);
        RivalProbeFrame r;rival_probe_snapshot(&r);
        assert(r.count==2 && !r.overflow && r.actor[0].handled && !r.actor[1].handled);
        assert(r.actor[0].calls==65 && r.actor[0].blocked_calls==off*65 && r.actor[0].words==100);
        assert(r.actor[1].direct_draws==64 && r.actor[1].blocked_draws==off*64);
        assert(sdk_calls-first_calls==2 && sdk_draws-first_draws==2 && commands-first_commands==372);
        assert(zero_primitives-first_zero==off*64); /* identical publication cadence */
    }
    rival_probe_select(ISO_RIVAL_COMMANDS);ge_submit_reset();
    for(unsigned i=0;i<5;i++){rival_probe_begin(i,0,18,1);assert(rival_probe_draw(3)==0);rival_probe_end(1);}
    RivalProbeFrame r;rival_probe_snapshot(&r);assert(r.count==4 && r.overflow==1);
    rival_probe_select(0);ge_submit_reset();rival_probe_snapshot(&r);
    assert(!r.count && !r.overflow && !r.mode && rival_probe_call(real_list)==real_list);
    puts("rival submission checks passed: scoped packet removal, fallback, publication cadence, overflow and restoration");
}
