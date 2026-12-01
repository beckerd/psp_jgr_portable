#ifndef JGR_PORTABLE_STAGE_DERIVED_H
#define JGR_PORTABLE_STAGE_DERIVED_H
#include "portable_stage.h"
#include <stdio.h>
/* Setup-only sidecars. JGS/JRS are newly generated seekable asset streams;
 * authored lower mip pixels are read from the user's verified disc. */
int jgr_stage_mips(JgrDisc *,FILE *jgs,unsigned stage,FILE *output);
int jgr_love_city_mips(JgrDisc *,FILE *stage1_jgs,FILE *output);
/* Optional bounded metadata cache, valid only for one immutable disc session.
 * The installer attaches/detaches the callback with stage_texture_capture.
 * No pixels or source payload survive the callback; misses use full matching. */
void jgr_stage_mips_cache_begin(JgrDisc *);
void jgr_stage_mips_cache_end(void);
void jgr_stage_mips_capture(JgrDisc *,const JgrStageTextureSource *,
                            const unsigned char *rgba,FILE *encoded,void *);
#ifdef JGR_STAGE_MIPS_TESTING
typedef struct {unsigned captured,sources,identity_hits,base_encodes,aliases,lower_candidates,eager_fallbacks;} JgrStageMipsStats;
void jgr_stage_mips_stats(JgrStageMipsStats *);
void jgr_stage_mips_stats_reset(void);
void jgr_stage_mips_test_limits(unsigned identities,unsigned aliases);
#endif
int jgr_stage_visibility(FILE *jgs,FILE *jrs,unsigned stage,FILE *output);
/* The same in two steps. Ranking each cell's patches is two thirds of the
 * work and needs nothing but arithmetic, so the Media Engine can do it while
 * the processor prepares the next city. A prepared city holds no file. */
typedef struct JgrStageVisibility JgrStageVisibility;
JgrStageVisibility *jgr_stage_visibility_prepare(FILE *jgs,FILE *jrs,unsigned stage);
size_t jgr_stage_visibility_bytes(const JgrStageVisibility *);
int jgr_stage_visibility_write(JgrStageVisibility *,FILE *output);
void jgr_stage_visibility_free(JgrStageVisibility *);
/* lend hands the ranking to the Media Engine: 1 when it took it. collect
 * waits for it: 1 its rows are in place; 0 they are not, and writing ranks
 * on the processor; -1 the same, the worker did not confirm stopping and
 * its workspace is given up. image copies the finished file, ranked rows
 * only, so that a caller can check it before trusting the worker's rows;
 * redo discards them. */
/* 0 when the heap had no room for the ranking workspace: writing then ranks
 * with the slower scan. */
int jgr_stage_visibility_fast(const JgrStageVisibility *);
int jgr_stage_visibility_lendable(const JgrStageVisibility *);
int jgr_stage_visibility_lend(JgrStageVisibility *);
int jgr_stage_visibility_lent(const JgrStageVisibility *);
int jgr_stage_visibility_collect(JgrStageVisibility *,unsigned timeout_us);
int jgr_stage_visibility_image(const JgrStageVisibility *,unsigned char *image,size_t bytes);
void jgr_stage_visibility_redo(JgrStageVisibility *);
/* Rebuild small pedestrian occlusion metadata from generated visual geometry.
 * Exact output ABI sizes bound all caller buffers; no source geometry is kept. */
int jgr_stage_ped_proxy(FILE *city,FILE *objects,FILE *placements,
                       void *roofs,unsigned roof_bytes,void *bodies,unsigned body_bytes,
                       void *banks,unsigned bank_bytes);
/* Independent halves allow capturing city metadata before the object bank
 * exists. Each bank output is one 28-byte record from the combined format. */
int jgr_stage_ped_city_proxy(FILE *city,FILE *placements,void *roofs,unsigned roof_bytes,
                            void *bank,unsigned bank_bytes);
int jgr_stage_ped_object_proxy(FILE *objects,void *bodies,unsigned body_bytes,
                              void *bank,unsigned bank_bytes);
#endif
