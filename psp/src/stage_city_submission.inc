/* Only the main city's stage_draw is bypassed. Its preparation, source
   selection and actor occlusion stay live, matching the pixel-only mask. */
#if JGR_CITY_SUBMISSION
#include "render_isolation.h"
static struct {
    const Stage *owner;const unsigned char *base;unsigned mode;
    CitySubmissionSample sample;
#if JGR_CITY_HYPOTHESES
    unsigned before[CITY_HYP_WORK_COUNT];
#endif
} city_submission;
void stage_city_submit_select(const Stage *s,unsigned mode)
{
    city_submission.owner=s;city_submission.base=s ? s->base:NULL;
    city_submission.mode=mode;city_submission.sample=(CitySubmissionSample){0};
#if JGR_GPU_FOCUS
    memset(&gpu_city,0,sizeof gpu_city);gpu_city.owner=s;gpu_city.base=s ? s->base:NULL;gpu_city.mode=mode;
#endif
}
void stage_city_submit_sample(CitySubmissionSample *out){*out=city_submission.sample;}
static int stage_city_submit_begin(const Stage *s)
{
    if(city_submission.owner!=s || city_submission.base!=s->base)return 0;
#if JGR_GPU_FOCUS
    gpu_city.drawing=1;gpu_city.eligible=gpu_city.triangles=gpu_city.disabled=0;
#endif
    CitySubmissionSample *v=&city_submission.sample;
#if JGR_CITY_HYPOTHESES
#define CITY_HYP_BEFORE(name) city_submission.before[CITY_HYP_##name]=profile.name;
    CITY_HYP_WORK(CITY_HYP_BEFORE)
#undef CITY_HYP_BEFORE
#endif
    *v=(CitySubmissionSample){.mode=city_submission.mode,.valid=stage_prepared.draw_valid,
        .entries=stage_prepared.draw_count[0]+stage_prepared.draw_count[1],
        .objects=stage_prepared.visible_count,.signature=2166136261u};
    /* Hash the admitted CPU records, never retained GPU pointers. Same
       bounded bookkeeping in all modes, including baseline and bypass. */
    if(v->valid)for(unsigned pass=0;pass<2;pass++) {
        v->signature=(v->signature^stage_prepared.draw_count[pass])*16777619u;
        for(unsigned i=0;i<stage_prepared.draw_count[pass];i++) {
            const StageDrawEntry *e=stage_prepared.draw+(pass ? STAGE_DRAW_ENTRIES-1-i:i);
            unsigned word=e->index|((unsigned)e->mask<<16)|((unsigned)e->flags<<24);
            v->signature=(v->signature^word)*16777619u;
        }
    }
    return city_submission.mode==ISO_CITY_BYPASS;
}
static void stage_city_submit_end(const Stage *s)
{
    if(city_submission.owner!=s || city_submission.base!=s->base)return;
    city_submission.sample.batches=s->drawn_batches;city_submission.sample.triangles=s->drawn_tris;
#if JGR_GPU_FOCUS
    city_submission.sample.texture_eligible=gpu_city.eligible;
    city_submission.sample.texture_triangles=gpu_city.triangles;
    city_submission.sample.texture_disabled=gpu_city.disabled;gpu_city.drawing=0;
#endif
#if JGR_CITY_HYPOTHESES
#define CITY_HYP_DELTA(name) city_submission.sample.work[CITY_HYP_##name]=profile.name-city_submission.before[CITY_HYP_##name];
    CITY_HYP_WORK(CITY_HYP_DELTA)
#undef CITY_HYP_DELTA
#endif
}
#else
#define stage_city_submit_begin(s) 0
#define stage_city_submit_end(s) ((void)0)
#endif
