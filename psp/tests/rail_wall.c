/* Noise Cancellation. Exercise the same 30 Hz movement entry point as play,
   with the actual Kogane rail, solid wall, landing floor and recovery volume. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "player.h"
#include "zones.h"

/* The host has 64-bit pointers. These HUD lookup tables are unused with
   the trick HUD blocked; its combo state still belongs to the real player. */
const char *TRICK_NAMES[7][30];
unsigned char TRICK_GRIND_IDS[16][2][6],TRICK_AIR_IDS[16][2][4];
int TRICK_POINTS[20],TRICK_BONUS[16];

void load_player_tables(void);

static void approach(Player *p,float x,float speed)
{
    player_init(p,x,-314.35f,897.6f);
    p->yaw=1.57079632679f;
    p->speed=speed;
    p->sub=4;
    p->state=2;
    p->vy=-1.f;
    p->water_enabled=p->stage_fall_recovery=1;
    p->trick_hud.blocked=1;
}

static void step(Player *p,const Collision *city,const Zones *zones)
{
    int zone=zone_of(zones,p->x,p->y+5.f,p->z);
    if(zone>=0)p->water_sector=zone;
    p->water_area=zone_area(zones,p->water_sector);
    player_update_axes(p,city,0.f,0.f,0,0,p->yaw,1.f/30.f);
}

static int into_wall(const Collision *city,const Zones *zones,float x,float speed)
{
    Player p;
    approach(&p,x,speed);
    int dismounted=0,splashed=0;
    for(int tick=0;tick<180;tick++) {
        int was_grinding=p.grinding;
        step(&p,city,zones);
        if(tick==0)assert(p.grinding);
        if(was_grinding && !p.grinding) {
            assert(!dismounted && p.rail_detached && p.state==2 && p.logical_motion==92);
            assert(p.x>596.f && p.x<598.f && p.speed==0.f);
            dismounted=1;
        }
        if(p.water.phase)splashed=1;
        /* Recovery relocates the skater to the authored safe point. */
        if(!splashed)assert(p.x<600.f);
        assert(p.y>-525.f);
    }
    assert(dismounted && p.state==1 && p.onground && !p.water.phase);
    if(splashed) {
        assert(p.health<p.health_max && p.x<596.f && p.y>-420.f);
    } else {
        assert(fabsf(p.y+325.f)<.01f && p.z<900.f);
    }
    return splashed;
}

static void open_end(const Collision *city,const Zones *zones)
{
    /* Shorten the same rail so the last ground ray misses on the impact
       tick. Its unobstructed counterpart must still allow an ordinary fall
       with forward momentum and the ability to catch the next rail. */
    int ids[]={8837,8838,8900};
    ColTri pieces[3];
    for(int i=0;i<3;i++) {
        const ColTri *current,*previous;
        assert(col_contact(city,ids[i],&current,&previous));
        pieces[i]=*current;
        if(i<2)for(int v=0;v<3;v++)
            if(pieces[i].v[3*v]>599.f)pieces[i].v[3*v]=596.f;
    }
    for(int wall=0;wall<=1;wall++) {
        Collision track={0};
        assert(!col_set_world(&track,pieces,2+wall));
        Player p;
        approach(&p,582.f,5.f);
        for(int tick=0;tick<20;tick++) {
            step(&p,&track,zones);
            if(tick==0)assert(p.grinding);
            if(!p.grinding)break;
        }
        assert(p.state==2 && !p.grinding && p.rail_detached==wall);
        if(wall)assert(p.logical_motion==92 && p.speed==0.f && p.x<598.f);
        else assert(p.logical_motion==74 && p.speed>0.f && p.x>596.f);
        col_free(&track);
    }
}

int main(void)
{
    load_player_tables();
    Collision city={0};
    Zones zones;
    assert(!col_load(&city,"stage2.col"));
    assert(!zones_load(&zones,"zones2.bin"));
    const float starts[]={536.6024f,550.f,565.f,580.f,585.f,588.f};
    const float speeds[]={2.8f,3.2f,3.7f,4.2f,5.f,8.f};
    int water=0;
    for(unsigned x=0;x<sizeof starts/sizeof *starts;x++)
        for(unsigned s=0;s<sizeof speeds/sizeof *speeds;s++)
            water+=into_wall(&city,&zones,starts[x],speeds[s]);
    assert(water>0 && water<36);

    /* The same rail ridden away from the wall remains traversable across
       multiple source triangles. */
    Player away;
    approach(&away,580.f,-3.f);
    for(int tick=0;tick<18;tick++) {
        step(&away,&city,&zones);
        assert(away.grinding && !away.rail_detached);
    }
    assert(away.x<540.f);
    open_end(&city,&zones);
    printf("36 rail approaches stopped, %d walkway landings, %d water recoveries\n",36-water,water);
    zones_free(&zones);
    col_free(&city);
}
