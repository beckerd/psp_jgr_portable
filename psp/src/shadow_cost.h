#ifndef JGR_SHADOW_COST_H
#define JGR_SHADOW_COST_H
#include <stdint.h>
#ifndef JGR_SHADOW_COST
#define JGR_SHADOW_COST 0
#endif
#define SHADOW_COST_PERIOD 32u
#define SHADOW_COST_BYTES (JGR_SHADOW_COST?8192u:0u)
#define SHADOW_COST_STAGES 7u
enum {
    SC_OTHER,SC_CITY_CULL,SC_CITY_TRANSFORM,SC_PLAYER_SETUP,SC_PLAYER_POSE,
    SC_PLAYER_TRANSFORM,SC_VOLUME,SC_CITY_CLIP,SC_PLAYER_CLIP,SC_CITY_PACKET,
    SC_PLAYER_PACKET,SC_WORLD_SUBMIT,SC_ACTOR_SUBMIT,SC_PHASES,SC_NONE=255
};
enum {SC_CITY_TESTS,SC_SECTOR_REJECTS,SC_CITY_REJECTS,SC_CITY_VERTICES,
    SC_PLAYER_BONES,SC_PLAYER_VERTICES,SC_PLAYER_REJECTS,SC_VOLUME_TRIANGLES,
    SC_CAPTURE_MESHES,SC_CAPTURE_VERTICES,SC_CAPTURE_TRIANGLES,SC_COUNTERS};
typedef struct {
    unsigned enabled,frame,stage,character,gameplay,phase,last,prepare_start,prepared,prepare_us;
    unsigned phase_us[SC_PHASES],calls[SC_PHASES],work[SC_COUNTERS];
    unsigned clock_reads,calibration_us,errors;
} ShadowCostFrame;
typedef struct {
    unsigned frames,samples,characters,errors,max_prepare_us;
    uint64_t prepare_us,phase_us[SC_PHASES],calls[SC_PHASES],work[SC_COUNTERS];
    uint64_t clock_reads,calibration_us,clock_estimate_us;
    ShadowCostFrame worst;
} ShadowCostTotal;
#if JGR_SHADOW_COST
extern ShadowCostFrame shadow_cost_current;
void shadow_cost_begin(unsigned frame,unsigned stage,unsigned character,int gameplay);
void shadow_cost_prepare_pause(void);
void shadow_cost_prepare_resume(void);
void shadow_cost_prepare_end(void);
void shadow_cost_finish(void);
void shadow_cost_snapshot(unsigned stage,int gameplay,ShadowCostTotal *out);
unsigned shadow_cost_storage(void);
unsigned shadow_cost_switch_timed(unsigned phase);
static inline unsigned shadow_cost_phase(unsigned phase)
{
    if(!shadow_cost_current.enabled)return SC_NONE;
    if(phase==shadow_cost_current.phase)return phase;
    return shadow_cost_switch_timed(phase);
}
static inline void shadow_cost_add(unsigned counter,unsigned amount)
{if(shadow_cost_current.enabled)shadow_cost_current.work[counter]+=amount;}
typedef struct {unsigned phase;} ShadowCostScope;
static inline ShadowCostScope shadow_cost_scope_begin(unsigned phase)
{return (ShadowCostScope){shadow_cost_phase(phase)};}
static inline void shadow_cost_scope_end(ShadowCostScope *scope)
{shadow_cost_phase(scope->phase);}
#define SHADOW_COST_SCOPE(name,phase) ShadowCostScope name __attribute__((cleanup(shadow_cost_scope_end)))=shadow_cost_scope_begin(phase)
#else
static inline void shadow_cost_begin(unsigned f,unsigned s,unsigned c,int g){(void)f;(void)s;(void)c;(void)g;}
static inline void shadow_cost_prepare_pause(void){}
static inline void shadow_cost_prepare_resume(void){}
static inline void shadow_cost_prepare_end(void){}
static inline void shadow_cost_finish(void){}
static inline void shadow_cost_add(unsigned c,unsigned n){(void)c;(void)n;}
#define SHADOW_COST_SCOPE(name,phase) ((void)0)
#endif
#endif
