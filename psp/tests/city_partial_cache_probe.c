/* Execute the production plan cache and VFPU proofs on PSP/PPSSPP using
   real city batches and a recorded approach/test/return call sequence.
   This measures cache decisions, not whole-game performance or GE timing. */
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <malloc.h>
#include "diagnostics.h"
#include "stage.h"
#include "clip_math.h"
PSP_MODULE_INFO("City cache lifecycle check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
static struct {const Stage *owner;float planes[6][4],guard[6][4];} stage_prepared;
static int mesh_clipping=1,clip_reject_enabled=1;
typedef struct {unsigned first,count;} StageIndexSpan;
typedef struct {StageIndexSpan span[32];unsigned count,indices,live_spans;} StageIndexRuns;
typedef struct {unsigned epoch,mask;StageIndexRuns runs;} CheckedPlan;
static int group_batch_indices_valid(const Stage *s,const JgsBatch *b)
{
    const unsigned short *ix=stage_batch_indices(s,b);
    if(b->n_idx%3)return 0;
    for(unsigned i=0;i<b->n_idx;i++)if(ix[i]>=b->n_vert)return 0;
    return 1;
}
/* A local include can select the archived implementation for the control. */
#include "stage_city_plan.inc"
static unsigned span_hash(const StageIndexRuns *r)
{
    unsigned h=2166136261u;
    for(unsigned i=0;i<r->count;i++){h=(h^r->span[i].first)*16777619u;h=(h^r->span[i].count)*16777619u;}
    return h;
}
static int read_exact(FILE *f,void *p,unsigned bytes)
{return fread(p,1,bytes,f)==bytes;}
static int safe_plan(const Stage *s,const JgsBatch *b,unsigned mask,const StageIndexRuns *r)
{
    const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b);
    for(unsigned at=0,span=0;at<b->n_idx;at+=3) {
        while(span<r->count && at>=r->span[span].first+r->span[span].count)span++;
        int included=span<r->count && at>=r->span[span].first;
        if(included && ((r->live_spans>>span)&1u))continue;
        unsigned outside=63;
        for(unsigned k=0;k<3;k++) {
            const JgsVert *p=v+ix[at+k];unsigned code=0;
            for(unsigned plane=0;plane<6;plane++) {
                const float *q=included ? stage_prepared.guard[plane]:stage_prepared.planes[plane];
                double d=(double)q[0]*p->x+(double)q[1]*p->y+(double)q[2]*p->z+q[3];
                if(included && (mask&(1u<<plane)) && d<0)return 0;
                if(d<0)code|=1u<<plane;
            }
            outside&=code;
        }
        if(!included && !outside)return 0;
    }
    return 1;
}
int main(void)
{
    FILE *out=fopen("cache-result.txt","wb"),*mesh=fopen("cache-mesh.bin","rb"),*trace=fopen("cache-frames.bin","rb");
    if(!out || !mesh || !trace)return 1;
    JgsHeader header={0};Stage s={.h=&header};unsigned fields[3];
    if(!read_exact(mesh,&header.n_batch,4) || header.n_batch>8192)return 2;
    s.batch=calloc(header.n_batch,sizeof *s.batch);s.batch_bounds=calloc(header.n_batch,sizeof *s.batch_bounds);
    s.geometry=calloc(header.n_batch,sizeof *s.geometry);if(!s.batch || !s.batch_bounds || !s.geometry)return 3;
    unsigned batches=0;
    while(read_exact(mesh,fields,sizeof fields)) {
        unsigned index=fields[0],nv=fields[1],ni=fields[2];
        if(index>=header.n_batch || nv>65535 || ni>65535)return 4;
        JgsBatch *b=s.batch+index;b->n_vert=nv;b->n_idx=ni;
        s.geometry[index].vertices=memalign(16,nv*sizeof(JgsVert));s.geometry[index].indices=memalign(16,ni*2);
        if(!s.geometry[index].vertices || !s.geometry[index].indices ||
           !read_exact(mesh,s.batch_bounds+index,sizeof(StageBatchBound)) ||
           !read_exact(mesh,s.geometry[index].vertices,nv*sizeof(JgsVert)) ||
           !read_exact(mesh,s.geometry[index].indices,ni*2))return 5;
        batches++;
    }
    fclose(mesh);stage_prepared.owner=&s;stage_city_plan_mode(1);
    CheckedPlan *checked=calloc(header.n_batch,sizeof *checked);if(!checked)return 9;
    float previous_planes[12][4];unsigned epoch=0;
    unsigned frames=0,errors=0,queries=0,certificates=0,proof_checks=0;
    fprintf(out,"START batches=%u\n",batches);fflush(out);
    while(read_exact(trace,fields,sizeof fields)) {
        unsigned phase=fields[0],step=fields[1],partial=fields[2],before[6],live=0,partial_calls=0;
        stage_partial_mode(partial);city_plan_frame++;city_plan_budget=CITY_PLAN_VERTICES;
        memcpy(before,city_plan_work,sizeof before);
        if(!read_exact(trace,stage_prepared.planes,96) || !read_exact(trace,stage_prepared.guard,96))return 6;
        if(!epoch || memcmp(previous_planes,stage_prepared.planes,96) || memcmp(previous_planes+6,stage_prepared.guard,96)) {
            epoch++;memcpy(previous_planes,stage_prepared.planes,96);memcpy(previous_planes+6,stage_prepared.guard,96);
        }
        for(;;) {
            unsigned row[7];if(!read_exact(trace,row,sizeof row))return 7;
            if(row[0]==0xffffffffu) {
                for(unsigned i=0;i<6;i++)if(row[i+1]!=city_plan_work[i]-before[i])errors++;
                break;
            }
            if(row[0]>=header.n_batch)return 8;
            const JgsBatch *b=s.batch+row[0];StageIndexRuns runs={0};
            unsigned result=city_plan_runs(&s,b,stage_prepared.planes,row[1],&runs);queries++;
            if(result!=row[2] || (result && (runs.count!=row[3] || runs.indices!=row[4] ||
               runs.live_spans!=row[5] || span_hash(&runs)!=row[6]))) {
                if(errors<5)fprintf(out,"MISMATCH phase=%u step=%u batch=%u result=%u/%u\n",phase,step,row[0],result,row[2]);
                errors++;
            }
            if(result) {
                certificates++;
                CheckedPlan *c=checked+row[0];
                /* Geometry is immutable. Exact planes, mask and spans make
                   repeating the independent triangle proof redundant. */
                if(c->epoch!=epoch || c->mask!=row[1] || memcmp(&c->runs,&runs,sizeof runs)) {
                    proof_checks++;
                    if(!safe_plan(&s,b,row[1],&runs)){if(errors<5)fprintf(out,"UNSAFE batch=%u\n",row[0]);errors++;}
                    c->epoch=epoch;c->mask=row[1];c->runs=runs;
                }
            }
            if(result==2){partial_calls++;for(unsigned i=0;i<runs.count;i++)if((runs.live_spans>>i)&1u)live+=runs.span[i].count/3;}
        }
        frames++;
        if(step==0 || step==29 || step==59 || step==119) {
            fprintf(out,"PHASE id=%u step=%u partial=%u lookups=%u hits=%u builds=%u partial_calls=%u live=%u errors=%u\n",
                phase,step,partial,city_plan_work[0]-before[0],city_plan_work[1]-before[1],city_plan_work[2]-before[2],partial_calls,live,errors);
            fflush(out);
        }
    }
    fprintf(out,"END frames=%u batches=%u queries=%u certificates=%u proof_checks=%u errors=%u\n",frames,batches,queries,certificates,proof_checks,errors);
    fclose(trace);fclose(out);sceKernelExitGame();return errors!=0;
}
