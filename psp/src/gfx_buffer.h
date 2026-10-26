#ifndef JGR_GFX_BUFFER_H
#define JGR_GFX_BUFFER_H
/* The pre-GU startup image and the renderer must publish the same front
   buffer. Keep its byte layout independent of the setup UI's 8888 screen. */
#ifndef JGR_COLOR_16BIT
#define JGR_COLOR_16BIT 1
#endif
#define GFX_BUFFER_WIDTH 512
#define GFX_BUFFER_HEIGHT 272
#define GFX_COLOR_BYTES (JGR_COLOR_16BIT ? 2u:4u)
#define GFX_DISPLAY_OFFSET (GFX_BUFFER_WIDTH*GFX_BUFFER_HEIGHT*GFX_COLOR_BYTES)
#endif
