#ifndef JGR_GRAFFITI_JPEG_H
#define JGR_GRAFFITI_JPEG_H
#include <stddef.h>
#include <stdint.h>

int graffiti_jpeg_read(const char *path,unsigned size,unsigned short *pixels,unsigned char *dist);

#define JGR_JPEG_ABI 0x4a504702u
/* Upper bound on newlib chunk metadata, rounding and alignment per allocation. */
#define JGR_JPEG_ALLOC_OVERHEAD 32u
int jgr_picture_decode(const char *path,unsigned size,unsigned short *pixels,unsigned char *dist,
                       size_t scratch_budget);
typedef void *(*JgrJpegAlloc)(void *p,size_t n);
typedef struct {
    uint32_t abi;
    unsigned size;
    const char *path;
    unsigned short *pixels;
    unsigned char *dist;
    JgrJpegAlloc allocate;
    uintptr_t game_gp;
    int *result;
    size_t scratch_budget;
} JgrJpegArgs;
#endif
