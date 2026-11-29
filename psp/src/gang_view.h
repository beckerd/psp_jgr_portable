#ifndef JGR_GANG_VIEW_H
#define JGR_GANG_VIEW_H
#include "gang.h"
#include "npc_visibility.h"
#include "charanim.h"

/* 06dd7c / 0c9d50 draw gate: 0 when the original would not draw the member,
   otherwise the opacity its additive material alpha would carry. */
static inline float gang_view_alpha(const Gang *g,const float root[16],const float view[16],const NpcVisibility *lens,int *model_mode)
{
    GangViewGate gate=gang_view_gate(g);
    *model_mode=1;
    if(!(gate.far>0.f))return 1.f;
    float depth;
    if(!npc_sphere_depth(lens,view,root,gate.centre,gate.radius,&depth)){
        *model_mode=0;
        return 0.f;
    }
    float scale=g->mode==4 ? lens->far_clip/200.f:1.f;
    int mode=source_fade_class(depth,gate.near*scale,gate.fade*scale,gate.far*scale);
    *model_mode=mode;
    return source_fade_opacity(mode,depth,gate.fade*scale,gate.far*scale);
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
