#include <assert.h>
#include <stdio.h>
#include "canplay.h"
#include "story.h"

static unsigned chimes;

static void sound(void *context,int bank,int program)
{
    assert(bank==PLAYER_SOUND_SYSTEM && program==15);
    chimes++;
}

static int pickup_at(Player *p,float dx,float dy,float dz)
{
    GraffitiSoul soul={.active=1,.position={p->x+dx,p->y+dy,p->z+dz}};
    Graffiti g={.souls=&soul,.nsouls=1};
    graffiti_souls_tick(&g,p,29);
    return soul.contact;
}

static void check_stances(void)
{
    Player p={.x=97.f,.y=12.f,.z=-1401.f,.health=10,.pose_valid=1};
    assert(pickup_at(&p,0,0,0) && pickup_at(&p,0,18,0));
    assert(pickup_at(&p,8.5f,8,0) && !pickup_at(&p,8.625f,8,0));
    assert(!pickup_at(&p,7,8,7) && !pickup_at(&p,0,21,0));
    p.grinding=1;
    assert(pickup_at(&p,0,17,0) && !pickup_at(&p,0,18,0));
    p.grinding=0;p.state=3;
    assert(!pickup_at(&p,0,18,0));
    p.state=2;
    assert(pickup_at(&p,0,21,0) && !pickup_at(&p,0,-3,0));
    assert(!pickup_at(&p,0,30,0) && !pickup_at(&p,0,6,30));
    p.health=0;assert(!pickup_at(&p,0,8,0));
    p.health=10;p.reset_query=1;assert(!pickup_at(&p,0,8,0));
    p.reset_query=0;p.pose_valid=0;assert(!pickup_at(&p,0,8,0));
}

int main(void)
{
    GraffitiSoul rows[]={
        {.id=10},{.id=44},{.area=1,.id=10},{.set=1,.id=78},{.id=11}
    };
    Graffiti g={.souls=rows,.nsouls=5,.can_sets=2};
    Player p={.health=10,.sound_event=sound,.x=30,.pose_valid=1,.y=-8};
    story[0x37a+11]=1;
    assert(graffiti_souls_begin(&g,0)==3);
    assert(!graffiti_cans_select(&g,0,1));
    assert(rows[0].active && rows[1].active && !rows[2].active && !rows[3].active && !rows[4].active);
    for(int i=0;i<29;i++)graffiti_souls_tick(&g,&p,29);
    assert(!chimes && rows[0].frame==0 && !rows[0].contact);
    p.x=8.625f;
    graffiti_souls_tick(&g,&p,29);
    assert(!rows[0].contact); /* Tangency alone does not collect. */
    p.x=8.5f;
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
    check_stances();
    puts("graffiti soul contact, animation, alias and chime checks passed");
    return 0;
}
