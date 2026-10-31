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
static const float *stage_batch_proof_extent(const Stage *s,const JgsBatch *b)
{(void)s;(void)b;return NULL;}
#include "stage_city_plan.inc"
static unsigned random_state=0x471295u;
static float random_signed(void)
{
    random_state=random_state*1664525u+1013904223u;
    return (float)(random_state>>8)*(2.f/16777216.f)-1.f;
}
static void certificate_travel(void)
{
    /* A 32-unit certificate can survive 24 units of adverse travel. The
       former half-margin test expired it at 16, despite the explicit
       rounding allowance and a still-positive distance at every vertex. */
    StageBatchBound bound={0,0,0,1};
    for(int direction=-1;direction<=1;direction++)for(unsigned side=0;side<2;side++) {
        if(direction && (direction>0)!=side)continue;
        float sign=side ? -1.f:1.f;
        float old[6][4]={{1,0,0,sign*33.5f}},now[6][4];
        memcpy(now,old,sizeof now);now[0][3]-=sign*24.f;
        assert(stage_plane_proof(&bound,old,now,1,32,direction,NULL));
        for(unsigned corner=0;corner<8;corner++) {
            double x=corner&1 ? 1.:-1.;
            assert(sign*(x+old[0][3])>32.);
            assert(sign*(x+now[0][3])>0.);
        }
        /* The numerical allowance is still reserved, even before crossing
           the actual plane. A genuinely crossed plane also always fails. */
        now[0][3]=old[0][3]-sign*31.9f;
        assert(!stage_plane_proof(&bound,old,now,1,32,direction,NULL));
        now[0][3]=old[0][3]-sign*34.f;
        assert(!stage_plane_proof(&bound,old,now,1,32,direction,NULL));
        /* Invalid builds have no certificate: their retry footprint must
           stay at its original half margin rather than grow with reuse. */
        now[0][3]=old[0][3]-sign*24.f;
        assert(!city_plan_planes_valid(&bound,old,now,1,32));
    }
}
static void directional_proofs(void)
{
    /* An independent double-precision corner oracle checks rotations and
       translations at large world coordinates, using both existing tight
       boxes and the larger sphere-derived fallback box. */
    unsigned accepted=0,rejected=0;
    for(unsigned trial=0;trial<12000;trial++) {
        StageBatchBound bound={random_signed()*20000.f,random_signed()*2000.f,random_signed()*20000.f,
            1.f+fabsf(random_signed())*100.f};
        float old[6][4]={0},now[6][4]={0},margin=32.f+.05f*bound.r;
        float extent[3];for(unsigned k=0;k<3;k++)extent[k]=bound.r*fabsf(random_signed());
        const float *tight=(trial&1) ? extent:NULL;
        int direction=(int)(trial%3)-1,outside=direction==1 || (!direction && (trial&1));
        for(unsigned p=0;p<6;p++) {
            for(unsigned k=0;k<3;k++)old[p][k]=random_signed();
            float center=old[p][0]*bound.cx+old[p][1]*bound.cy+old[p][2]*bound.cz;
            float radius=0;for(unsigned k=0;k<3;k++)radius+=fabsf(old[p][k])*(tight ? tight[k]:bound.r);
            old[p][3]=(outside ? -1.f:1.f)*(radius+margin*1.1f)-center;
            for(unsigned k=0;k<3;k++)now[p][k]=old[p][k]+random_signed()*.15f;
            now[p][3]=old[p][3]+random_signed()*100.f;
            for(unsigned k=0;k<3;k++)now[p][3]-=(now[p][k]-old[p][k])*(&bound.cx)[k];
        }
        unsigned mask=trial%3 ? 1u<<(trial%6):63;
        if(!stage_plane_proof(&bound,old,now,mask,margin,direction,tight)){rejected++;continue;}
        accepted++;
        for(unsigned corner=0;corner<8;corner++)for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
            double distance=now[p][3];
            for(unsigned k=0;k<3;k++) {
                double position=(double)(&bound.cx)[k]+((corner&(1u<<k)) ? 1.:-1.)*(tight ? tight[k]:bound.r);
                distance+=(double)now[p][k]*position;
            }
            assert(outside ? distance<0:distance>0);
        }
    }
    assert(accepted>2000 && rejected>2000);
    StageBatchBound bound={0,0,0,100};
    float old[6][4]={{1,0,0,200}},now[6][4]={{1,0,0,700}};
    assert(stage_plane_proof(&bound,old,now,1,32,-1,NULL));
    assert(!stage_plane_proof(&bound,old,now,1,32,1,NULL));
    assert(!city_plan_planes_valid(&bound,old,now,1,32)); /* failed builds stay symmetric */
    now[0][3]=-300;
    assert(!stage_plane_proof(&bound,old,now,1,32,-1,NULL));
    assert(stage_plane_proof(&bound,old,now,1,32,1,NULL));
    now[0][3]=NAN;assert(!stage_plane_proof(&bound,old,now,1,32,-1,NULL));
    now[0][3]=INFINITY;assert(!stage_plane_proof(&bound,old,now,1,32,1,NULL));
    now[0][3]=-INFINITY;assert(!stage_plane_proof(&bound,old,now,1,32,1,NULL));
    float thin[3]={100,.01f,.01f};now[0][3]=200;now[0][1]=1;
    assert(!stage_plane_proof(&bound,old,now,1,32,0,NULL));
    assert(stage_plane_proof(&bound,old,now,1,32,0,thin));
}
static void screen_only_plan(void)
{
    JgsHeader h={.n_batch=1,.n_vert=6,.n_idx=6};
    JgsBatch b={.n_vert=6,.n_idx=6};StageBatchBound bound={-50,0,0,51};
    JgsVert v[6]={0};unsigned short ix[6]={0,1,2,3,4,5};
    for(unsigned i=0;i<3;i++)v[i].x=-100;
    Stage s={.h=&h,.batch=&b,.batch_bounds=&bound,.vert=v,.idx=ix};
    stage_plan_clear(NULL);stage_prepared.owner=&s;
    memset(stage_prepared.guard,0,sizeof stage_prepared.guard);
    for(unsigned p=0;p<6;p++)stage_prepared.guard[p][3]=100;
    stage_prepared.guard[0][0]=1;stage_prepared.guard[0][3]=10;
    memcpy(stage_prepared.planes,stage_prepared.guard,sizeof stage_prepared.planes);
    stage_city_plan_mode(1);stage_partial_mode(1);city_plan_frame++;city_plan_budget=1024;
    StageIndexRuns runs={0};unsigned builds=city_plan_work[2];
    assert(city_plan_runs(&s,&b,stage_prepared.planes,1,&runs)==2);
    assert(runs.count==1 && runs.span[0].first==3 && runs.indices==3 && runs.live_spans==1);
    assert(city_plan_fresh_batch==&b);
    /* The guard and its mask change drastically. Only the omitted first
       triangle depends on the old view; the surviving one is always LIVE. */
    stage_prepared.guard[0][3]=-300;city_plan_budget=0;
    assert(city_plan_runs(&s,&b,stage_prepared.planes,63,&runs)==2);
    assert(!city_plan_fresh_batch && city_plan_work[2]==builds+1);
    /* Changing the actual screen to expose that omitted triangle must
       invalidate the recipe even though no inside proof is required. */
    stage_prepared.planes[0][3]=200;
    assert(!city_plan_runs(&s,&b,stage_prepared.planes,63,&runs));
    stage_plan_clear(NULL);stage_prepared.owner=NULL;
}
static void moving_retry(void)
{
    JgsHeader h={.n_batch=1,.n_vert=3,.n_idx=3};JgsBatch b={.n_vert=3,.n_idx=3};
    StageBatchBound bound={0,0,0,1};JgsVert v[3]={0};unsigned short ix[3]={0,1,2};
    Stage s={.h=&h,.batch=&b,.batch_bounds=&bound,.vert=v,.idx=ix};
    stage_plan_clear(NULL);stage_prepared.owner=&s;
    memset(stage_prepared.guard,0,sizeof stage_prepared.guard);
    for(unsigned p=0;p<6;p++)stage_prepared.guard[p][3]=100;
    stage_prepared.guard[0][0]=1;
    memcpy(stage_prepared.planes,stage_prepared.guard,sizeof stage_prepared.planes);
    city_plan_frame=100;city_plan_budget=1024;StageIndexRuns runs={0};
    assert(city_plan_runs(&s,&b,stage_prepared.planes,1,&runs)==1 && runs.indices==3);
    unsigned builds=city_plan_work[2];
    stage_prepared.guard[0][3]=stage_prepared.planes[0][3]=-100;
    for(unsigned age=1;age<4;age++) {
        city_plan_frame=100+age;city_plan_budget=1024;
        assert(!city_plan_runs(&s,&b,stage_prepared.planes,1,&runs));
        assert(!city_plan_fresh_batch && city_plan_work[2]==builds);
    }
    city_plan_frame=104;city_plan_budget=1024;
    assert(city_plan_runs(&s,&b,stage_prepared.planes,1,&runs)==1 && !runs.indices);
    assert(city_plan_work[2]==builds+1 && city_plan_budget==1021);
    stage_plan_clear(NULL);stage_prepared.owner=NULL;
}
static void repair_lifetime(void)
{
    JgsHeader h={.n_batch=1,.n_vert=54,.n_idx=54};
    JgsBatch batch={.n_vert=54,.n_idx=54};StageBatchBound bound={100,0,0,201};
    JgsVert v[54]={0};unsigned short ix[54];
    Stage s={.h=&h,.batch=&batch,.batch_bounds=&bound,.vert=v,.idx=ix};
    for(unsigned i=0;i<54;i++){ix[i]=(unsigned short)i;v[i].x=i<3 ? -100:(i/3)&1 ? 100:300;}
    for(unsigned trial=0;trial<5;trial++) {
        stage_plan_clear(NULL);stage_prepared.owner=&s;city_plan_frame=100;
        memset(stage_prepared.guard,0,sizeof stage_prepared.guard);
        for(unsigned p=0;p<6;p++)stage_prepared.guard[p][3]=1000;
        stage_prepared.guard[0][0]=1;stage_prepared.guard[0][3]=50;
        memcpy(stage_prepared.planes,stage_prepared.guard,sizeof stage_prepared.planes);
        stage_prepared.planes[0][3]=10;
        batch.n_vert=batch.n_idx=trial==4 ? 54:9;
        city_plan_budget=1024;StageIndexRuns runs={0};
        assert(city_plan_runs(&s,&batch,stage_prepared.planes,1,&runs)==1);
        assert(runs.indices==batch.n_idx-3 && runs.count==1 && runs.span[0].first==3);
        CityPlan *entry=NULL;
        for(unsigned i=0;i<CITY_PLAN_SLOTS;i++)if(city_plans[i].batch==&batch)entry=city_plans+i;
        assert(entry && !entry->screen_delta);
        unsigned original_screen=entry->anchor,classified=city_plan_work[3],failures=city_plan_work[5];
        city_plan_frame=104;repair_frame=city_plan_frame;repair_active=1;
        stage_prepared.guard[0][3]=-180;city_plan_budget=trial==1 ? 0:1024;
        if(trial==3)city_plan_view_generation=UINT_MAX;
        assert(city_plan_runs(&s,&batch,stage_prepared.planes,1,&runs)==2);
        assert(runs.indices==batch.n_idx-3);
        if(trial==1 || trial==4) {
            /* No budget or too many repaired spans: every retained index
               remains live, and no partially written scratch is consumed. */
            assert(runs.count==1 && runs.live_spans==1 && !city_plan_fresh_batch);
            assert(!entry->screen_delta && entry->anchor==original_screen);
            if(trial==4)assert(city_plan_work[5]==failures+1);
        } else if(trial==3) {
            /* Generation wrap cleared the old screen proof. A full build
               must replace it, even when its numeric ID happens to recur. */
            assert(!entry->screen_delta && entry->anchor==1 && city_plan_fresh_batch==&batch);
            assert(city_plan_work[3]-classified>6);
        } else {
            assert(entry->screen_delta==1 && entry->anchor-entry->screen_delta==original_screen);
            assert(city_plan_fresh_batch==&batch && city_plan_work[3]-classified==6);
            assert(runs.count==2 && runs.live_spans==1);
        }
        city_plan_budget=0;
        if(trial==2) {
            /* Recycle just the older SCREEN anchor. The newer guard anchor
               remains valid and must not authorize the old omissions. */
            float moved[6][4];memcpy(moved,stage_prepared.guard,sizeof moved);
            for(unsigned i=0;i<CITY_PLAN_VIEWS-1;i++){moved[0][3]=-300.f-i;city_plan_anchor(moved,moved);}
            assert(city_plan_views[entry->anchor&(CITY_PLAN_VIEWS-1)].generation==entry->anchor);
        } else stage_prepared.planes[0][3]=200; /* reveal the omitted triangle */
        assert(!city_plan_runs(&s,&batch,stage_prepared.planes,1,&runs));
    }
    stage_plan_clear(NULL);stage_prepared.owner=NULL;
}
int main(void)
{
    certificate_travel();
    directional_proofs();
    screen_only_plan();
    moving_retry();
    repair_lifetime();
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
    /* Translation farther inside survives even beyond the old symmetric
       allowance. Reversing it across the plane must immediately fall back. */
    city_plan_budget=0;
    stage_prepared.guard[0][3]=stage_prepared.planes[0][3]=150;
    assert(city_plan_runs(&s,batches,stage_prepared.planes,1,&runs)==2);
    assert(city_plan_work[2]==builds);
    stage_prepared.guard[0][3]=stage_prepared.planes[0][3]=-50;
    assert(!city_plan_runs(&s,batches,stage_prepared.planes,1,&runs));
    stage_prepared.guard[0][3]=stage_prepared.planes[0][3]=50;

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
    assert(sizeof city_plans+sizeof city_plan_views+sizeof city_plan_fresh_codes+128<=STAGE_CITY_PLAN_BYTES);
}
