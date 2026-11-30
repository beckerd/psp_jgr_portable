#ifndef JGR_GARAGE_RENDER_LIST_H
#define JGR_GARAGE_RENDER_LIST_H

/* Garage and movie lists can be split. Call at a draw boundary, before taking
   pointers into GU memory for the next draw. */
#if defined(__PSP__) || defined(JGR_TEST_GARAGE_RENDER_LIST)
extern int gfx_room_list_active;
void gfx_room_reserve(unsigned bytes);
void chars_forget_list_packets(void);
static inline void garage_list_batch(unsigned vertices,unsigned indices,int clipped)
{
    if(!gfx_room_list_active)return;
    /* Clipping a room triangle against six planes fits the clipper's
       27 output vertices. A resident cel boundary emits up to nine.
       Include CPU skin data, GE commands, alignment and state changes.
       Grouped GE skinning can combine several original material batches;
       even the entire largest resident's weights/indices fit in 74 KiB. */
    unsigned bytes=32768u+vertices*36u+indices*(clipped ? 224u:96u);
    gfx_room_reserve(bytes<96u*1024u ? 96u*1024u:bytes);
}
#else
#define gfx_room_list_active 0
static inline void garage_list_batch(unsigned vertices,unsigned indices,int clipped)
{(void)vertices;(void)indices;(void)clipped;}
#endif
#endif
