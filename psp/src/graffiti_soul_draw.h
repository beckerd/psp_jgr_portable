#ifndef JGR_GRAFFITI_SOUL_DRAW_H
#define JGR_GRAFFITI_SOUL_DRAW_H
#include "charanim.h"
#include "graffiti.h"
#include "object_view.h"

void chars_prepare_soul(const Chars *bank);
void chars_draw_souls(Chars *bank,const Graffiti *g,const float planes[6][4],const ObjectView *view);
#endif
