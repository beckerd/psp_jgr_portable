#ifndef JGR_PORTABLE_CONVERT_H
#define JGR_PORTABLE_CONVERT_H
#include "portable_disc.h"
#include <stdio.h>
/* Streaming output; temporary decode buffers are freed before returning. */
int jgr_convert_tex2d(JgrDisc *,const JgrDiscFile *,unsigned maximum,FILE *);
int jgr_convert_list2d(JgrDisc *,const JgrDiscFile *,uint32_t base,
                      uint32_t table,unsigned count,FILE *);
/* Reusable bounded texture primitives. Caller frees the returned buffer.
   Half-size reduction may premultiply its input in place. */
unsigned char *jgr_pvr_decode_payload(const unsigned char *,unsigned bytes,
    unsigned pixel_format,unsigned data_format,unsigned width,unsigned height);
/* Write the original square PVR levels as swizzled PSP tiles. An optional
   shared palette must reproduce every level in the original color format. */
int jgr_pvr_model_mips(const unsigned char *,unsigned bytes,unsigned pixel_format,
    unsigned data_format,unsigned source_width,unsigned base_width,int try_indexed,FILE *,
    unsigned *layout,unsigned *alpha,unsigned *palette_bytes);
/* The same chain where the levels hold more than 256 colours: the caller's
   reducer is given every texel's stored 16-bit colour, level after level from
   the base and row after row, and fills a palette of at most 256 colours and
   one index per texel. A chain that fits is written exactly as above. The
   reducer returns 0 with its palette, a positive value to decline (the chain
   then stays in direct colours), or a negative value when it failed: the
   conversion fails with the reducer's errno, so that running out of memory
   never changes the bytes written. */
typedef int (*JgrMipReducer)(unsigned pixel_format,const uint16_t *colors,unsigned count,
    uint16_t palette[256],unsigned *palette_count,unsigned char *indices);
int jgr_pvr_model_mips_reduced(const unsigned char *,unsigned bytes,unsigned pixel_format,
    unsigned data_format,unsigned source_width,unsigned base_width,JgrMipReducer,FILE *,
    unsigned *layout,unsigned *alpha,unsigned *palette_bytes);
unsigned char *jgr_rgba_half_bicubic(unsigned char *,unsigned width,unsigned height);
#endif
