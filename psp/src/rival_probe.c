#include "rival_probe.h"
#if JGR_RIVAL_TEST
#include <string.h>
#include "render_isolation.h"
static unsigned selected,scoped;
static RivalProbeFrame frame;
static RivalProbeActor *actor;
/* Keep the outer CALL and its normal publication cadence. The GE returns
   immediately instead of executing the rival's bone/material/geometry list.
   Static lifetime; the ordinary cached-list publisher writes back this data. */
static const unsigned empty_list[16] __attribute__((aligned(64)))={0x0b000000u};
void rival_probe_select(unsigned mode){selected=mode;scoped=0;actor=NULL;}
void rival_probe_reset(void){memset(&frame,0,sizeof frame);frame.mode=selected;scoped=0;actor=NULL;}
void rival_probe_begin(unsigned slot,unsigned member,unsigned kind,unsigned model)
{
    scoped=1;actor=NULL;
    if(frame.count==RIVAL_PROBE_ACTORS){frame.overflow++;return;}
    actor=frame.actor+frame.count++;
    *actor=(RivalProbeActor){.slot=slot,.member=member,.kind=kind,.model=model};
}
void rival_probe_end(unsigned handled){if(actor)actor->handled=handled;scoped=0;actor=NULL;}
void rival_probe_packet(unsigned words,unsigned batches,unsigned vertices,unsigned triangles)
{if(actor){actor->words+=words;actor->batches+=batches;actor->vertices+=vertices;actor->triangles+=triangles;}}
const void *rival_probe_call(const void *commands)
{
    unsigned off=scoped && selected==ISO_RIVAL_COMMANDS;
    if(actor){actor->calls++;actor->blocked_calls+=off;}
    return off ? empty_list:commands;
}
int rival_probe_draw(int count)
{
    unsigned off=scoped && selected==ISO_RIVAL_COMMANDS;
    if(actor){actor->direct_draws++;actor->blocked_draws+=off;}
    /* A late ME job still runs the normal CPU pose/material fallback. A
       zero-count PRIM prevents its geometry; reports flag these frames since
       they retain bone/material commands and cannot prove full packet cost. */
    return off ? 0:count;
}
void rival_probe_snapshot(RivalProbeFrame *out){*out=frame;if(scoped)out->overflow++;}
#endif
