#include "canplay.h"
#include "rival_body.h"
#include "story.h"

/* The Soul keeps its five-unit pickup sphere. The skater uses the same
   standing, grinding and airborne capsule as rival contact. Even its
   farthest endpoint plus both radii lies inside the original 30-unit gate. */
static int soul_touches_skater(const float position[3],const Player *p)
{
    const float radius=5.f+SKATER_BODY_RADIUS;
    float dx=position[0]-p->x,dz=position[2]-p->z;
    float horizontal=dx*dx+dz*dz;
    if(horizontal>=radius*radius)return 0;
    float low,high,dy=position[1]-p->y;
    skater_body_heights(p,&low,&high);
    float closest=dy<low ? low : dy>high ? high : dy;
    float gap=dy-closest;
    return horizontal+gap*gap<radius*radius;
}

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
        if(player->pose_valid && player->health>0 && !player->reset_query)
            s->contact=soul_touches_skater(s->position,player);
    }
    /* 0520c2: the player's first soul contact requests SYS_SE program 15. */
    if(chime && !player->sound_blocked && player->sound_event)
        player->sound_event(player->sound_context,PLAYER_SOUND_SYSTEM,15);
}
