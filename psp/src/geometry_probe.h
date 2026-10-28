#ifndef JGR_GEOMETRY_PROBE_H
#define JGR_GEOMETRY_PROBE_H
#include "diagnostics.h"
#include "city_profile.h"
#include "geometry_probe_shared.h"
#define GEOMETRY_PROBE_BYTES (JGR_GEOMETRY_PROBE ? 24576u:0u)
#if JGR_GEOMETRY_PROBE
int crash_hw_counter(unsigned command,JgrHwStamp *out);
void geometry_probe_request(void);
void geometry_probe_scene(unsigned frame,unsigned stage,int eligible,const float eye[3],const float clip[16]);
int geometry_probe_begin_frame(void);
void geometry_probe_phase(unsigned phase);
void geometry_probe_batch(unsigned batch,unsigned mask);
void geometry_probe_work(unsigned tested,unsigned classified,unsigned clipped,unsigned draws);
void geometry_probe_timing(const CityTiming *);
void geometry_probe_end_frame(int publication_error);
int geometry_probe_ready(void);
int geometry_probe_save(void);
void geometry_probe_status(char *out,unsigned bytes);
#else
static inline void geometry_probe_phase(unsigned phase){(void)phase;}
static inline void geometry_probe_batch(unsigned batch,unsigned mask){(void)batch;(void)mask;}
static inline void geometry_probe_work(unsigned a,unsigned b,unsigned c,unsigned d){(void)a;(void)b;(void)c;(void)d;}
static inline void geometry_probe_timing(const CityTiming *t){(void)t;}
#endif
#endif
