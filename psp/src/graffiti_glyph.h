#ifndef JGR_GRAFFITI_GLYPH_H
#define JGR_GRAFFITI_GLYPH_H

/* One of the five original letter shapes, projected into a 64-square
 * coverage mask. The editor caches these across frames. */
int graffiti_glyph_mask(int japanese,int member,unsigned shape,unsigned char pixels[4096]);

#endif
