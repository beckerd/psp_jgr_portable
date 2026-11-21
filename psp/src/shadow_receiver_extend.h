#ifndef JGR_SHADOW_RECEIVER_EXTEND_H
#define JGR_SHADOW_RECEIVER_EXTEND_H

#include <stdint.h>

enum {
    MASK_WIDTH=240, MASK_HEIGHT=136, MASK_STRIDE=256,
    MASK_RADIUS=12, MASK_LIT=0, MASK_SHADED=1, MASK_UNKNOWN=2*(MASK_RADIUS+1)
};

/* A captured RGB565 texel stores 2*Manhattan distance plus its source
   lighting bit. Equidistant lit and shaded seeds favor lit. The even cap
   keeps pixels beyond the radius lit as well.
   R5 bits 0..4 hold the entire code, and red bit 3 of sampled RGB888
   identifies a shaded texel, including before extension. */
static inline unsigned receiver_nearest(unsigned seed,unsigned horizontal,unsigned vertical)
{
    unsigned step=2+(horizontal<vertical ? horizontal:vertical);
    return seed<step ? seed:step;
}

/* The 64-byte-aligned mask has a 512-byte stride. Ordinary eight-texel
   runs in clear screen space can skip all distance updates in one test. */
typedef uint32_t ReceiverMaskWord __attribute__((may_alias));
static inline int receiver_empty_span(const uint16_t *row,const uint16_t *adjacent)
{
    const ReceiverMaskWord *a=(const ReceiverMaskWord *)row;
    const ReceiverMaskWord *b=(const ReceiverMaskWord *)adjacent;
    const unsigned empty=MASK_UNKNOWN|(MASK_UNKNOWN<<16);
    return !((a[0]^empty)|(a[1]^empty)|(a[2]^empty)|(a[3]^empty)|
             (b[0]^empty)|(b[1]^empty)|(b[2]^empty)|(b[3]^empty));
}

static inline void extend_receiver_lighting(uint16_t mask[MASK_HEIGHT][MASK_STRIDE])
{
    for(unsigned y=0;y<MASK_HEIGHT;y++) {
        uint16_t *row=mask[y];
        const uint16_t *above=y ? mask[y-1]:row;
        unsigned left=MASK_UNKNOWN;
        for(unsigned x=0;x<MASK_WIDTH;x+=8) {
            if(left>=MASK_UNKNOWN-2 && receiver_empty_span(row+x,above+x)){left=MASK_UNKNOWN;continue;}
            for(unsigned i=x;i<x+8;i++) {
                left=receiver_nearest(row[i],left,above[i]);
                row[i]=left;
            }
        }
    }
    for(unsigned y=MASK_HEIGHT;y-->0;) {
        uint16_t *row=mask[y];
        const uint16_t *below=y+1<MASK_HEIGHT ? mask[y+1]:row;
        unsigned right=MASK_UNKNOWN;
        for(unsigned end=MASK_WIDTH;end;end-=8) {
            unsigned start=end-8;
            if(right>=MASK_UNKNOWN-2 && receiver_empty_span(row+start,below+start)){right=MASK_UNKNOWN;continue;}
            for(unsigned i=end;i-->start;) {
                right=receiver_nearest(row[i],right,below[i]);
                row[i]=right;
            }
        }
    }
}
#endif
