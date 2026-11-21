#ifndef JGR_GFX_BUFFER_H
#define JGR_GFX_BUFFER_H
/* The pre-GU startup image and the renderer must publish the same front
   buffer. Keep its byte layout independent of the setup UI's 8888 screen. */
#ifndef JGR_COLOR_16BIT
/* Visual backtrack trial: full-colour output, with the same 16-bit depth.
   Define JGR_COLOR_16BIT=1 to compare the previous framebuffer format. */
#define JGR_COLOR_16BIT 0
#endif
#define GFX_BUFFER_WIDTH 512
#define GFX_BUFFER_HEIGHT 272
#define GFX_COLOR_BYTES (JGR_COLOR_16BIT ? 2u:4u)
#define GFX_DISPLAY_OFFSET (GFX_BUFFER_WIDTH*GFX_BUFFER_HEIGHT*GFX_COLOR_BYTES)
/* Byte offset of the render target in EDRAM, including after a buffer swap. */
unsigned gfx_draw_buffer_offset(void);
#endif
