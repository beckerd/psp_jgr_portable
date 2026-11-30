#ifndef GRAFFITI_EDITOR_H
#define GRAFFITI_EDITOR_H
#include "list2d.h"

void graffiti_editor_begin(void);
/* The pad axes are the raw PSP 0..255 values. */
int graffiti_editor_step(unsigned pressed, unsigned held, int lx, int ly);
void graffiti_editor_draw(const List2dSet *lists, const Tex2dSet *textures);
void graffiti_editor_end(void);

#endif
