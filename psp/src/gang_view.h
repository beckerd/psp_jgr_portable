#ifndef JGR_GANG_VIEW_H
#define JGR_GANG_VIEW_H
#include "gang.h"
#include "npc_visibility.h"
#include "charanim.h"

/* 06dd7c / 0c9d50 draw gate: 0 when the original would not draw the member,
   otherwise the opacity its additive material alpha would carry. */
static inline float gang_view_alpha(const Gang *g,const float root[16],const float view[16],int *model_mode)
{
    GangViewGate gate=gang_view_gate(g);
    *model_mode=1;
    if(!(gate.far>0.f))return 1.f;
    float p[3];
    for(int k=0;k<3;k++)p[k]=root[k*4]*gate.centre[0]+root[k*4+1]*gate.centre[1]+root[k*4+2]*gate.centre[2]+root[k*4+3];
    float depth=-(view[8]*p[0]+view[9]*p[1]+view[10]*p[2]+view[11]);
    int mode=source_fade_class(depth,gate.near,gate.fade,gate.far);
    *model_mode=mode;
    return source_fade_opacity(mode,depth,gate.fade,gate.far);
}
/* 0df5ac binds the waiting pair until the departure handler at 0dfe5e
   swaps in the running pair. Damage can change the AI state independently. */
static inline Chars *gang_render_model(Chars *roster,Chars waiting[3],const Gang *g,int mode,int *model)
{
    if(g->mode==1 && g->kind>=18 && g->kind<=20 && !g->solo_departed) {
        Chars *bank=waiting+(g->kind-18);
        unsigned row=mode==1 ? g->solo_skin:3;
        if(bank->h && row<bank->h->n_chars && bank->chars[row].nbones) {
            *model=row;
            return bank;
        }
    }
    *model=chars_source_lod_model(roster,*model,mode);
    return roster;
}
#endif
