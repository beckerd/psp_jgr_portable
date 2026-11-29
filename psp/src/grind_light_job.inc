/* The flashing trim uses immutable world-space vertices. Accepted ranges
   reference their resident indices directly; only new clipped corners need
   frame storage. Keep the same ordered depth spans as the stage renderer. */
#include "grind_light_job.h"
#include "grind_light_depth.h"
#include "stage_clip_planes.h"
#include "skyclip.h"

enum {LIGHT_START,LIGHT_TASK,LIGHT_OBJECT,LIGHT_CLASSIFY,LIGHT_TRIANGLES,LIGHT_DONE};

static int light_sphere_mask(const float planes[6][4],float x,float y,float z,float radius)
{
    int mask=0;
    for(unsigned i=0;i<6;i++){
        const float *p=planes[i];
        float d=p[0]*x+p[1]*y+p[2]*z+p[3];
        if(d < -radius)return -1;
        if(d < radius)mask|=1u<<i;
    }
    return mask;
}

static void light_task(GrindLightJob *j)
{
    unsigned i=j->next++;
    const GrindLight *l=j->sources+i;
    j->admit[i]=!!(l->source_flags&8) ||
        object_circle_visible(&j->medium,l->position[0],l->position[1],l->position[2]);
    unsigned offset=0;
    if(j->admit[i]){
        unsigned clock=j->clocks[i];
        if(clock<l->times[7])
            for(unsigned k=0;k<7;k++)if(clock>=l->times[k])offset+=30;
        if(l->first<GRIND_LIGHT_OBJECTS && l->count<=GRIND_LIGHT_OBJECTS-l->first)
            j->objects|=((UINT64_C(1)<<l->count)-1u)<<l->first;
    }
    j->offset[i]=(unsigned char)offset;
}

static void light_finish_object(GrindLightJob *j,int valid)
{
    if(!valid){
        j->run_count=j->first_run;
        j->vertex_count=j->first_vertex;
    }
    j->ready[j->next++]=valid;
    j->phase=LIGHT_OBJECT;
}

static void light_begin_object(GrindLightJob *j)
{
    const Stage *s=j->stage;
    unsigned idx=j->next;
    j->first_run=j->run_count;j->first_vertex=j->vertex_count;
    j->object_mask[idx]=-1;
    if(!(j->objects&(UINT64_C(1)<<idx))){light_finish_object(j,1);return;}
    const JgsObj *o=s->obj+idx;
    /* Both supported original and restored light banks have one batch per
       object. A changed layout needs its own verified output directory. */
    if(o->n_batch!=1 || o->first_batch>=GRIND_LIGHT_OBJECTS){light_finish_object(j,0);return;}
    int mask=0;
    if(j->has_clip){
        if(light_sphere_mask(j->planes,o->cx,o->cy,o->cz,o->r)<0){light_finish_object(j,1);return;}
        mask=light_sphere_mask(j->guard,o->cx,o->cy,o->cz,o->r);
    }
    j->object_mask[idx]=mask;j->batch=o->first_batch;
    j->batch_mask[j->batch]=mask;
    if(mask<0){light_finish_object(j,1);return;}
    const JgsBatch *b=s->batch+j->batch;
    if(mask && b->n_vert>sizeof j->codes){light_finish_object(j,0);return;}
    j->batches[j->batch].first_run=j->run_count;
    j->batches[j->batch].run_count=0;j->index=j->vertex=0;
    j->phase=mask ? LIGHT_CLASSIFY:LIGHT_TRIANGLES;
}

static unsigned light_bias(const GrindLightJob *j,unsigned index)
{
    if(!j->depth_bias)return 0;
    const GrindLightDepth *depth=grind_light_depth+j->batch;
    unsigned face=index/3;
    for(unsigned i=0;i<2;i++){
        if(face>=depth->spans[i].first && face<depth->spans[i].end)return depth->bias;
    }
    return 0;
}

static int light_append_run(GrindLightJob *j,unsigned first,unsigned count,unsigned bias,unsigned expanded)
{
    if(!count)return 1;
    GrindLightBatch *b=j->batches+j->batch;
    if(b->run_count){
        GrindLightRun *r=j->runs+j->run_count-1;
        if(r->expanded==expanded && r->bias==bias && r->first+r->count==first){
            r->count+=count;return 1;
        }
    }
    if(j->run_count>=GRIND_LIGHT_RUNS)return 0;
    j->runs[j->run_count++]=(GrindLightRun){first,count,bias,expanded};
    b->run_count++;
    return 1;
}

static void light_classify(GrindLightJob *j,const JgsVert *v,unsigned mask)
{
    unsigned code=0;
    for(;mask;mask&=mask-1){
        unsigned bit=mask&-mask;
        const float *p=j->guard[__builtin_ctz(bit)];
        if(p[0]*v->x+p[1]*v->y+p[2]*v->z+p[3]<0.f)code|=bit;
    }
    j->codes[j->vertex++]=(unsigned char)code;
}

static int light_same_point(const JgsVert *a,const JgsVert *b)
{return a->x==b->x && a->y==b->y && a->z==b->z;}

static int light_clip(GrindLightJob *j,const JgsVert tri[3],unsigned bias)
{
    JgsVert out[27];unsigned vectors=0;
    unsigned count=skyclip_triangle_inner(tri,j->planes,out,&vectors);
    unsigned first=j->vertex_count;
    for(unsigned k=0;k<count;k+=3){
        JgsVert *v=out+k;
        if(light_same_point(v,v+1) || light_same_point(v+1,v+2) || light_same_point(v,v+2))continue;
        if(3>GRIND_LIGHT_VERTICES-j->vertex_count)return 0;
        memcpy(j->vertices+j->vertex_count,v,3*sizeof *v);j->vertex_count+=3;
    }
    return light_append_run(j,first,j->vertex_count-first,bias,1);
}

static unsigned light_indices(GrindLightJob *j,const JgsBatch *b)
{
    unsigned first=j->index,bias=light_bias(j,first);
    if(!j->batch_mask[j->batch]){
        /* Fully accepted fixtures have at most five authored depth spans.
           Advance directly to the next boundary, including unbiased gaps. */
        unsigned end=b->n_idx;
        if(j->depth_bias)for(unsigned k=0;k<2;k++){
            const GrindLightSpan *span=grind_light_depth[j->batch].spans+k;
            unsigned a=3u*span->first,z=3u*span->end;
            if(a>first && a<end)end=a;
            if(z>first && z<end)end=z;
        }
        j->index=end;
        if(!light_append_run(j,first,end-first,bias,0))light_finish_object(j,0);
        return 2;
    }
    j->index+=3;
    const unsigned short *ix=stage_batch_indices(j->stage,b)+first;
    if(ix[0]>=b->n_vert || ix[1]>=b->n_vert || ix[2]>=b->n_vert){light_finish_object(j,0);return 1;}
    unsigned a=j->codes[ix[0]],bc=j->codes[ix[1]],c=j->codes[ix[2]];
    if(a&bc&c)return 2;
    if(!(a|bc|c)){
        if(!light_append_run(j,first,3,bias,0))light_finish_object(j,0);
        return 3;
    }
    const JgsVert *v=stage_batch_vertices(j->stage,b);
    JgsVert tri[3]={v[ix[0]],v[ix[1]],v[ix[2]]};
    if(!light_clip(j,tri,bias))light_finish_object(j,0);
    return 16;
}

int grind_light_step(GrindLightJob *j)
{
    unsigned work=0;
    while(work<32){
        if(j->phase==LIGHT_DONE)return 1;
        if(j->phase==LIGHT_START){
            memset(j->ready,0,sizeof j->ready);
            j->run_count=j->vertex_count=j->next=0;
            if(!j->stage || !j->stage->h || j->stage->h->n_obj!=GRIND_LIGHT_OBJECTS ||
               j->stage->h->n_batch!=GRIND_LIGHT_OBJECTS || j->count>GRIND_LIGHT_GROUPS){
                j->phase=LIGHT_DONE;return 1;
            }
            if(j->count)j->objects=0;
            if(j->has_clip)clip_planes(j->clip,j->planes,j->guard);
            if(j->widen_sides && j->has_clip){
                grind_retained_side_planes(j->clip,j->planes);
                work+=8;
            }
            j->phase=LIGHT_TASK;work+=12;continue;
        }
        if(j->phase==LIGHT_TASK){
            if(j->next<j->count){light_task(j);work+=3;continue;}
            j->next=0;j->phase=LIGHT_OBJECT;
        }
        if(j->phase==LIGHT_OBJECT){
            if(j->next==GRIND_LIGHT_OBJECTS){j->phase=LIGHT_DONE;return 1;}
            light_begin_object(j);work+=3;continue;
        }
        const JgsBatch *b=j->stage->batch+j->batch;
        if(j->phase==LIGHT_CLASSIFY){
            const JgsVert *v=stage_batch_vertices(j->stage,b);
            while(j->vertex<b->n_vert && work<32){
                light_classify(j,v+j->vertex,j->batch_mask[j->batch]);work+=2;
            }
            if(j->vertex==b->n_vert)j->phase=LIGHT_TRIANGLES;
            continue;
        }
        if(j->index+2<b->n_idx)work+=light_indices(j,b);
        else {light_finish_object(j,1);work++;}
    }
    return 0;
}
