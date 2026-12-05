#ifndef JGR_TANK_ORDERS_H
#define JGR_TANK_ORDERS_H
#include <stdint.h>
/* Original 0741c8 / 07425c / 0742a0 / 074378 / 074408: the task that hands a
   standing or tank squad its orders. Each creator gives it a block of its own
   (police 1ba120, riot police 1c9d00, paratroopers 1c9c28, assassins 1c9b88,
   tanks 1c8fe0): the ticks between two volleys, the ticks between two members
   of one volley, and how many orders a volley holds. The caller supplies the
   members' flag words in list order. These are independent root groups
   (+ec == 0), as authored. No allocation, terrain probes, animation
   evaluation or rendering here.
   Returns 1 on the update that gives the command (096178 event 2) and 2 on
   the one that starts a volley (event 3); only some kinds have a voice. */
typedef struct {int clock,cursor,delay,left,state;} TankOrders;
typedef struct {unsigned interval,spacing;int budget;} SquadOrdersPar;
static inline int squad_orders_tick(TankOrders *o,const SquadOrdersPar *par,unsigned *flags,
    unsigned *members,int count,int another_attacking,int police_attack,
    int continue_attack)
{
    int said=0;
    switch(o->state) {
    case 0:o->state=1;o->cursor=0;break;
    case 1:
        if((unsigned)o->clock>=par->interval && (*flags&2)) {
            if(another_attacking){*flags&=~2u;break;}
            int busy=0;for(int i=0;i<count;i++)busy|=members[i]&2;
            /* A member still at it: stand down and ask again half an interval on. */
            if(busy){*flags&=~2u;o->clock=(int)(par->interval/2);break;}
            o->state=2;
        }
        break;
    case 2:
        o->left=par->budget;*flags|=8;o->cursor=0;o->delay=0;o->state=3;said=1;
        break;
    case 3:
        if(!(*flags&2) || (*flags&0x10)){o->state=0;*flags&=~2u;break;}
        if((unsigned)o->clock>=par->interval){o->clock=0;*flags|=0x80000000u;o->left=par->budget;said=2;}
        if(!(*flags&0x80000000u)) {
            if(police_attack || !continue_attack || (*flags&0x4000))*flags&=~2u;
            break;
        }
        if(o->left<1 || o->cursor>=count || police_attack) {
            *flags&=~0x80000000u;o->cursor=0;
        } else if((unsigned)++o->delay>=par->spacing) {
            o->delay=0;
            if(members[o->cursor]&0x40){members[o->cursor]|=0x80000002u;o->left--;}
            o->cursor++;
        }
        break;
    }
    o->clock++;
    return said;
}
/* Tank's 1c8fe0 parameters: 90 ticks between bursts, 9 between members, at
   most 5 orders. Sound events 2/3 are empty for tank kinds 10/30. */
static inline void tank_orders_tick(TankOrders *o,unsigned *flags,
    unsigned *members,int count,int another_attacking,int police_attack,
    int continue_attack)
{
    static const SquadOrdersPar tank={90,9,5};
    squad_orders_tick(o,&tank,flags,members,count,another_attacking,police_attack,continue_attack);
}
#endif
