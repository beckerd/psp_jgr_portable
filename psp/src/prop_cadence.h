#ifndef JGR_PROP_CADENCE_H
#define JGR_PROP_CADENCE_H
/* Visual snapshots only. Adjacent owners refresh on opposite rendered
   frames. First visibility, reset and compatibility changes refresh now;
   ordinary motion may retain exactly the previous frame's visual state. */
typedef struct {unsigned selected,refreshed,valid;} PropCadence;
static inline int prop_cadence_refresh(PropCadence *c,unsigned epoch,unsigned owner,int force,int enabled)
{
    if(c->valid && c->selected==epoch && !force)return 0;
    c->selected=epoch;
    if(!c->valid || force || !enabled || epoch-c->refreshed>1u || !((epoch+owner)&1u)) {
        c->valid=1;c->refreshed=epoch;return 1;
    }
    return 0;
}
#endif
