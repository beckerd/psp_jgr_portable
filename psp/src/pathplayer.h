#ifndef JGR_PATHPLAYER_H
#define JGR_PATHPLAYER_H
#include "pathworld.h"
#include "player.h"
#include "player_body.h"
/* Player-side traffic contact publication. Damage/recovery is applied by
   the caller; the separate slip path is not part of this query. */
typedef struct {
    float previous[20][3];int valid;
    unsigned contacts,limbs,handle,group,samples;
    float speed;int mode,yaw;
    /* A distant miss needs current source values for NEXT tick's impact
       velocity, but does not need twenty world-space limb transforms. */
    PlayerBodySnapshot deferred;
    unsigned previous_deferred;
} PathPlayerContacts;
int pathplayer_sample(PathPlayerContacts *,const PathWorld *,const Player *);
#include "pathplayer_profile.h"
#endif
