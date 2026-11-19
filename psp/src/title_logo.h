#ifndef JGR_TITLE_LOGO_H
#define JGR_TITLE_LOGO_H
#include "charanim.h"

enum { TITLE_TILE_WIDTH=256,TITLE_TILE_HEIGHT=112 }; /* logical rows, doubled in the render target */

void chars_title_prepare(Chars *bank,const float root[16],const float projection[16],const float view[16]);
int chars_title_draw(Chars *bank,const float root[16],const float projection[16],
                     const float view[16],float frame,int hold_first_three);
void gfx_title_region_begin(int x,int y,int width,int height);
void gfx_title_region_end(int x,int y,int width,int height);
#endif
