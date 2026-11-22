/* Benten chase, second Noise Tank. The U.S. Dreamcast capture credits a
   completed rail tag on tick 75 and an airborne tag on tick 122. */
#include <assert.h>
#include <math.h>
#include <limits.h>
#include <pspctrl.h>
#include "poison_route.h"

const char *TRICK_NAMES[7][30];
unsigned char TRICK_GRIND_IDS[16][2][6],TRICK_AIR_IDS[16][2][4];
int TRICK_POINTS[20],TRICK_BONUS[16];
void load_player_tables(void);

static void complete_tag(TitleRoute *route,const Collision *city,const CtrlStream *stream,
                         unsigned credit,unsigned reattach,unsigned rail_exit,unsigned defeated,float final_x)
{
    Player p;
    player_init(&p,stream->x,stream->y,stream->z);
    p.world_stage=3;p.trick_hud.blocked=1;
    player_set_character(&p,stream->chr);
    const float start[]={stream->x,stream->y,stream->z};
    const int32_t angles[]={(int32_t)stream->w5,stream->yaw,(int32_t)stream->w7};
    rival_recorded_start(&p,start,angles,stream->speed);
    RivalRouteHistory history={0};
    CtrlPlay input;
    ctrl_play_start(&input,stream);
    for(unsigned tick=1;tick<credit;tick++) {
        assert(ctrl_play_tick(&input));
        if(tick>=credit-32 && p.logic_tick && p.state!=1 && !p.grinding) {
            float pos[3]={p.x,p.y,p.z};
            assert(rival_recorded_release(route,0,&p,city,&input,&history,4));
            p.x=pos[0];p.y=pos[1];p.z=pos[2];
        }
        assert(recorded_rival_apply(route,0,tick-1,&p,NULL,12,NULL,NULL));
        rival_route_observe(&history,&p);
    }
    assert(p.state==(reattach ? 2:3));
    assert(rival_recorded_release(route,0,&p,city,&input,&history,UINT_MAX));
    float x,y;
    unsigned buttons;
    ctrl_play_input(&input,&x,&y,&buttons);
    unsigned held=((buttons&1)?PSP_CTRL_CROSS:0)|((buttons&4)?GAME_SPRAY:0)|((buttons&8)?GAME_BOOST:0);
    unsigned exit_tick=0,hold_tick=0,reattached=0;
    float landing[3]={0};
    /* Credit retains the last held buttons and never generates another jump edge. */
    for(unsigned tick=credit;tick<=defeated+100;tick++) {
        int before=p.state;
        if(p.state==1 || p.state==11)player_rival_tagged_tick(&p);
        else player_update_axes(&p,city,x,y,held,0,p.cam_yaw,1.f/30.f);
        if(p.state==3 && before==2) {
            reattached=tick;
            assert(p.logical_motion==42);
        }
        if(p.state==2 && before==3)exit_tick=tick;
        if(p.state==11 && before!=11) {
            hold_tick=tick;
            landing[0]=p.x;landing[1]=p.y;landing[2]=p.z;
        } else if(before==11)assert(p.x==landing[0] && p.y==landing[1] && p.z==landing[2]);
        assert(p.logic_tick==tick);
    }
    assert(exit_tick==rail_exit && hold_tick==defeated && p.logical_motion==19);
    assert(reattached==reattach);
    assert(fabsf(p.x-final_x)<.001f && fabsf(p.y-8.9977684f)<.001f && fabsf(p.z+527.f)<.001f);
}

int main(void)
{
    load_player_tables();
    Collision city={0};
    CtrlSet controls={0};
    TitleRoute route={0};
    assert(!col_load(&city,"stage3.col"));
    assert(!ctrl_load(&controls,"set22_ctrl.bin"));
    assert(!title_route_load_chase(&route,"noise_rival1.bin"));
    const CtrlSub *sub=ctrl_sub(&controls,0);
    assert(sub && gang_route_validate(&route,sub,1,12));
    const CtrlStream *stream=sub->streams+sub->segs[1][0].stream;
    complete_tag(&route,&city,stream,75,0,178,193,292.697174f);
    complete_tag(&route,&city,stream,122,154,180,195,292.092316f);
    title_route_free(&route);ctrl_free(&controls);col_free(&city);
    return 0;
}
