#ifndef JGR_VIEW_PROBE_H
#define JGR_VIEW_PROBE_H
#include "diagnostics.h"
#include "view_modes.h"

#ifndef JGR_VIEW_DIAGNOSTIC
#define JGR_VIEW_DIAGNOSTIC 0
#endif
#if JGR_VIEW_DIAGNOSTIC && (JGR_DIAGNOSTICS || JGR_FPS_LOGGING || JGR_VIEW_CAPTURE)
#error "The Triangle view diagnostic uses ordinary gameplay pacing and its own presentation counters"
#endif
#if JGR_VIEW_DIAGNOSTIC
#define VIEW_PROBE_BYTES 8192u
/* Scene is called before the first render preparation of each eligible frame.
   Submission and presentation can occur on opposite sides of the next scene. */
void view_probe_start(unsigned stage, unsigned mission, unsigned set, int zone,
                      const float eye[3], const float clip[16]);
void view_probe_scene(unsigned stage, unsigned mission, unsigned set, int zone,
                      const float eye[3], const float clip[16]);
void view_probe_cancel(void);
unsigned view_probe_mode(void);
int view_probe_audio_bypass(void);
int view_probe_active(void);
enum ViewReceiverWork { VIEW_RECEIVER_UNTRACKED, VIEW_RECEIVER_CAPTURE, VIEW_RECEIVER_EXTEND, VIEW_RECEIVER_HOLD, VIEW_RECEIVER_WORK_COUNT };
void view_probe_receiver_work(enum ViewReceiverWork work);
void view_probe_begin_frame(void);
void view_probe_city_submit(void);
void view_probe_city_ready(void);
void view_probe_submit(void);
void view_probe_present(unsigned refreshes, unsigned before_fence_us,
                        unsigned fence_us, unsigned next_logic_us);
int view_probe_needs_save(void);
void view_probe_save(void);
int view_probe_browse(int step);
int view_probe_status(char *first, char *second, unsigned capacity);
#else
#define VIEW_PROBE_BYTES 0u
static inline unsigned view_probe_mode(void) { return VIEW_NORMAL; }
static inline int view_probe_active(void) { return 0; }
#endif
#endif
