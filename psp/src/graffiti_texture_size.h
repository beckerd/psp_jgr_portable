#ifndef JGR_GRAFFITI_TEXTURE_SIZE_H
#define JGR_GRAFFITI_TEXTURE_SIZE_H
/* Selected runtime ARGB4444 art: S=128x128, M=256x128, XL=256x128.
   The portable texture cap halves XL's original 512-pixel width. Movie
   validation, loading and binding must agree with the installed bank. */
static inline unsigned graffiti_texture_width(unsigned size)
{return size<3 ? (size ? 256u:128u):0;}
static inline unsigned graffiti_texture_height(unsigned size)
{return size<3 ? 128u:0;}
static inline unsigned graffiti_texture_pixels(unsigned size)
{return graffiti_texture_width(size)*graffiti_texture_height(size);}
static inline unsigned graffiti_texture_bytes(unsigned size)
{return graffiti_texture_pixels(size)*2u;}
#endif
