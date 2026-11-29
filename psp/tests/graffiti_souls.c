#include <assert.h>
#include <stdio.h>
#include "canplay.h"
#include "player_body.h"
#include "story.h"

static PlayerBodyGeometry pose;
static unsigned body_queries,chimes;

const PlayerBodyGeometry *player_body_geometry(const Player *p,unsigned mask)
{
    assert(mask==0xfffff);
    body_queries++;
    return &pose;
}

static void sound(void *context,int bank,int program)
{
    assert(bank==PLAYER_SOUND_SYSTEM && program==15);
    chimes++;
}

int main(void)
{
    GraffitiSoul rows[]={
        {.id=10},{.id=44},{.area=1,.id=10},{.set=1,.id=78},{.id=11}
    };
    Graffiti g={.souls=rows,.nsouls=5,.can_sets=2};
    Player p={.health=10,.sound_event=sound,.x=30};
    story[0x37a+11]=1;
    assert(graffiti_souls_begin(&g,0)==3);
    assert(!graffiti_cans_select(&g,0,1));
    assert(rows[0].active && rows[1].active && !rows[2].active && !rows[3].active && !rows[4].active);
    pose.spheres[8][3]=2;
    for(int i=0;i<29;i++)graffiti_souls_tick(&g,&p,29);
    assert(!body_queries && !chimes && rows[0].frame==0 && !rows[0].contact);
    p.x=29;pose.spheres[8][0]=7;
    graffiti_souls_tick(&g,&p,29);
    assert(body_queries==1 && !rows[0].contact); /* tangent spheres */
    pose.spheres[8][0]=6.5f;
    graffiti_souls_tick(&g,&p,29);
    assert(rows[0].contact && rows[1].contact && !chimes && !story_mission_souls());
    p.x=60;
    graffiti_souls_tick(&g,&p,29);
    assert(chimes==1 && story_mission_souls()==2 && story_notification_take()==45);
    assert(rows[0].taken && rows[0].active && rows[2].taken && !story[0x37a+10]);
    graffiti_souls_tick(&g,&p,29);
    assert(!rows[0].active && !rows[1].active && chimes==1);
    assert(!graffiti_cans_select(&g,0,2) && !rows[2].active);
    assert(!graffiti_cans_select(&g,0,1) && !rows[0].active);
    puts("graffiti soul contact, animation, alias and chime checks passed");
    return 0;
}
