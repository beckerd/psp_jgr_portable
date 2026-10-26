#ifndef JGR_VIEW_CAPTURE_H
#define JGR_VIEW_CAPTURE_H
/* Only complete eligible frames advance the manual capture. The first two
   detailed frames settle timer/pipeline transitions; eight are measured. */
#define VIEW_CAPTURE_BASELINE 32u
#define VIEW_CAPTURE_WARMUP 2u
#define VIEW_CAPTURE_SAMPLES 8u
typedef struct {
    unsigned requested,remaining,request_frame,generation;
    unsigned last_slot,last_ok,cancelled;
} ViewCapture;
enum { VIEW_CAPTURE_IDLE,VIEW_CAPTURE_BEGIN,VIEW_CAPTURE_SAVE,VIEW_CAPTURE_CANCEL };
static inline void view_capture_request(ViewCapture *v)
{if(!v->remaining)v->requested=1;}
static inline void view_capture_button(ViewCapture *v,unsigned button,unsigned *pressed,unsigned *held)
{
    if(*pressed&button)view_capture_request(v);
    *pressed&=~button;*held&=~button;
}
static inline unsigned view_capture_level(const ViewCapture *v)
{return !v->remaining ? 0:v->remaining>VIEW_CAPTURE_SAMPLES ? 1:2;}
static inline int view_capture_complete(ViewCapture *v,int valid,unsigned frame,unsigned generation,unsigned history)
{
    if(!valid || (v->remaining && v->generation!=generation)) {
        int cancel=v->requested || v->remaining;
        v->requested=v->remaining=0;
        if(cancel){v->cancelled=1;return VIEW_CAPTURE_CANCEL;}
        return VIEW_CAPTURE_IDLE;
    }
    if(v->remaining)return --v->remaining ? VIEW_CAPTURE_IDLE:VIEW_CAPTURE_SAVE;
    if(!v->requested)return VIEW_CAPTURE_IDLE;
    v->requested=0;
    if(history<VIEW_CAPTURE_BASELINE){v->cancelled=1;return VIEW_CAPTURE_CANCEL;}
    v->remaining=VIEW_CAPTURE_WARMUP+VIEW_CAPTURE_SAMPLES;
    v->generation=generation;v->request_frame=frame;v->cancelled=0;
    return VIEW_CAPTURE_BEGIN;
}
#endif
