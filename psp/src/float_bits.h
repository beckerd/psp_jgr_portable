#ifndef JGR_FLOAT_BITS_H
#define JGR_FLOAT_BITS_H
#include <stdint.h>
/* C union representation access, without arithmetic or aliasing casts.
   The PSP compiler lowers this to register moves/aligned loads. Its small
   memcpy idiom instead emits unaligned loads and a temporary stack store.
   Use only for typed floats; unaligned asset byte streams still use memcpy. */
static inline uint32_t jgr_float_bits(float f)
{union {float f;uint32_t u;} v={.f=f};return v.u;}
static inline float jgr_float_from_bits(uint32_t u)
{union {float f;uint32_t u;} v={.u=u};return v.f;}
#endif
