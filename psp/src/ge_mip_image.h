#ifndef JGR_GE_MIP_IMAGE_H
#define JGR_GE_MIP_IMAGE_H

#include <pspgu.h>
#include <stdint.h>
#include "ge_list.h"

/* Set one intermediate image of a mip chain. The caller must finish the
   same texture bind with sceGuTexImage before submitting any geometry.
   That final SDK call flushes the texture cache for the entire chain. */
static inline void ge_mip_image(unsigned level,unsigned width,unsigned height,
                                unsigned stride,const void *pixels)
{
#ifdef __PSP__
    /* Same address, buffer-width and log2-size words as sceGuTexImage.
       Both dimensions are validated powers of two, including 1x1. */
    uintptr_t addr=(uintptr_t)pixels;
    unsigned *words=gu_list->current;
    words[0]=((0xa0u+level)<<24)|(addr&0xffffffu);
    words[1]=((0xa8u+level)<<24)|((addr>>8)&0xf0000u)|stride;
    words[2]=((0xb8u+level)<<24)|((31u-__builtin_clz(height))<<8)|(31u-__builtin_clz(width));
    gu_list->current=words+3;
#else
    sceGuTexImage(level,width,height,stride,pixels);
#endif
}
#endif
