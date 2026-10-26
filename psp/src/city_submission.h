#ifndef JGR_CITY_SUBMISSION_H
#define JGR_CITY_SUBMISSION_H
#include <stdint.h>
#if JGR_CITY_HYPOTHESES
#include "city_profile.h"
#define CITY_HYP_WORK(X) \
    X(fast_triangles) X(tested_triangles) X(rejected_triangles) X(clipped_triangles) \
    X(clipped_vertices) X(classified_vertices) X(scalar_vertices) X(draw_calls) \
    X(cached_calls) X(material_calls) X(joined_draws) X(joined_index_bytes) \
    X(index_cache_hits) X(clip_reject_tests) X(clip_reject_hits) X(prop_instance_draws)
enum {
#define CITY_HYP_ENUM(name) CITY_HYP_##name,
    CITY_HYP_WORK(CITY_HYP_ENUM)
#undef CITY_HYP_ENUM
    CITY_HYP_WORK_COUNT
};
typedef struct {
    uint64_t phase[CITY_PHASE_COUNT],calls[CITY_PHASE_COUNT],work[CITY_HYP_WORK_COUNT];
    uint64_t prepare_us,draw_us,clock_reads,errors,enabled_frames;
    unsigned calibration_steps,calibration_us;
} CityHypothesisWindow;
typedef struct {unsigned geometry_us,index_us,material_us,submit_us,draw_us,reads,errors,mode;} CityHypothesisSample;
#endif
typedef struct {
    unsigned mode,valid,entries,objects,batches,triangles,signature;
#if JGR_GPU_FOCUS
    unsigned texture_eligible,texture_triangles,texture_disabled;
#endif
#if JGR_CITY_HYPOTHESES
    unsigned work[CITY_HYP_WORK_COUNT];
#endif
} CitySubmissionSample;
typedef struct {
    uint64_t entries,objects,batches,triangles;
    unsigned frames,signature,changed;
} CitySubmissionWindow;
#endif
