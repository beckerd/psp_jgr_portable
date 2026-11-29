#include "canplay.h"
#include "player_body.h"
#include "story.h"

unsigned graffiti_souls_begin(Graffiti *g,unsigned set)
{
    unsigned available=0;
    for(unsigned i=0;i<g->nsouls;i++) {
        GraffitiSoul *s=g->souls+i;
        s->taken=!story_soul_available(s->id);
        s->active=s->contact=s->frame=0;
        if(s->set==set && !s->taken)available++;
    }
    return available;
}

void graffiti_souls_tick(Graffiti *g,Player *player,unsigned motion_frames)
{
    const PlayerBodyGeometry *body=NULL;
    int chime=0;
    for(unsigned i=0;i<g->nsouls;i++) {
        GraffitiSoul *s=g->souls+i;
        if(!s->active)continue;
        /* 0db208 draws the contact frame, then deletes the task next tick. */
        if(s->taken){s->active=0;continue;}
        if(++s->frame>=motion_frames)s->frame=0;
        if(s->contact) {
            s->contact=0;s->taken=1;
            if(story_soul_collect(s->id)) {
                chime=1;
                for(unsigned j=0;j<g->nsouls;j++)
                    if(g->souls[j].id==s->id)g->souls[j].taken=1;
            }
            continue;
        }
        /* 0db3b4 registers the five-unit sphere strictly within 30 units.
           Use the completed player pose only when there is a nearby soul. */
        float dx=s->position[0]-player->x,dy=s->position[1]-player->y,dz=s->position[2]-player->z;
        if(dx*dx+dy*dy+dz*dz>=900.f || player->reset_query || player->health<=0)continue;
        if(!body)body=player_body_geometry(player,0xfffff);
        if(!body)continue;
        float sphere[4]={s->position[0],s->position[1],s->position[2],5.f};
        for(unsigned j=0;j<20;j++) {
            if(body->spheres[j][3]>0 && player_body_sphere_overlap(body->spheres[j],sphere)) {
                s->contact=1;break;
            }
        }
    }
    /* 0520c2: the player's first soul contact requests SYS_SE program 15. */
    if(chime && !player->sound_blocked && player->sound_event)
        player->sound_event(player->sound_context,PLAYER_SOUND_SYSTEM,15);
}
