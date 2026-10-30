#include <assert.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#include "diagnostics.h"
#include "stage.h"
#include "clip_math.h"
static struct {const Stage *owner;float planes[6][4],guard[6][4];} stage_prepared;
static int mesh_clipping=1,clip_reject_enabled=1;
typedef struct {unsigned first,count;} StageIndexSpan;
typedef struct {StageIndexSpan span[32];unsigned count,indices,live_spans;} StageIndexRuns;
static int group_batch_indices_valid(const Stage *s,const JgsBatch *b)
{return b->n_idx%3==0 && b->n_vert<=s->h->n_vert && b->n_idx<=s->h->n_idx;}
#include "stage_city_plan.inc"
int main(void)
{
    JgsHeader h={.n_batch=2,.n_vert=51,.n_idx=51};
    JgsBatch batches[2]={{.n_vert=48,.n_idx=48},{.n_vert=48,.n_idx=48}};
    StageBatchBound bounds[2]={{-25,.5f,0,26},{-25,.5f,0,26}};
    JgsVert vertices[51]={0};unsigned short indices[51];
    Stage s={.h=&h,.batch=batches,.batch_bounds=bounds,.vert=vertices,.idx=indices};
    for(unsigned i=0;i<51;i++) {
        indices[i]=(unsigned short)i;vertices[i].x=(i/3)&1 ? -50:0;
        vertices[i].y=(float)(i%3)*.5f;
    }
    stage_prepared.owner=&s;stage_city_plan_mode(1);stage_partial_mode(1);
    for(unsigned p=0;p<6;p++)stage_prepared.guard[p][3]=100;
    stage_prepared.guard[0][0]=1;stage_prepared.guard[0][3]=50;
    memcpy(stage_prepared.planes,stage_prepared.guard,sizeof stage_prepared.planes);
    city_plan_frame=1;city_plan_budget=1024;StageIndexRuns runs={0};
    assert(city_plan_runs(&s,batches,stage_prepared.planes,1,&runs)==2);
    assert(runs.count==16 && runs.indices==48 && runs.live_spans==0xaaaau);
    unsigned generation=city_plan_view_generation;
    assert(city_plan_runs(&s,batches+1,stage_prepared.planes,1,&runs)==2);
    assert(city_plan_view_generation==generation); /* one shared camera */
    unsigned builds=city_plan_work[2],hits=city_plan_work[1];
    assert(city_plan_runs(&s,batches,stage_prepared.planes,1,&runs)==2);
    assert(city_plan_work[2]==builds && city_plan_work[1]==hits+1);

    /* Recycle the anchor's slot while leaving its recipe in the cache. */
    float moved[6][4];memcpy(moved,stage_prepared.planes,sizeof moved);
    for(unsigned i=0;i<CITY_PLAN_VIEWS;i++) {
        moved[0][3]=60.f+i;city_plan_anchor(moved,moved);
    }
    assert(city_plan_views[generation&(CITY_PLAN_VIEWS-1)].generation!=generation);
    city_plan_frame+=16;city_plan_budget=0;hits=city_plan_work[1];
    assert(!city_plan_runs(&s,batches,stage_prepared.planes,1,&runs));
    assert(city_plan_work[1]==hits); /* never reuse another camera's proof */
    city_plan_budget=48;
    assert(city_plan_runs(&s,batches,stage_prepared.planes,1,&runs)==2);
    assert(city_plan_work[2]==builds+1);

    /* A seventeenth alternating span must fall back, never truncate. */
    stage_plan_clear(NULL);batches[0].n_vert=batches[0].n_idx=51;
    city_plan_frame++;city_plan_budget=1024;unsigned failures=city_plan_work[5];
    assert(!city_plan_runs(&s,batches,stage_prepared.planes,1,&runs));
    assert(city_plan_work[5]==failures+1);

    city_plan_view_generation=UINT_MAX;moved[0][3]=-77;
    assert(city_plan_anchor(moved,moved)==1);
    for(unsigned i=0;i<CITY_PLAN_SLOTS;i++)assert(!city_plans[i].batch);
    assert(sizeof city_plans+sizeof city_plan_views+128<=STAGE_CITY_PLAN_BYTES);
}
