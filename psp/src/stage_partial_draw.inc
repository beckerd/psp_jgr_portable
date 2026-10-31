/* The caller has a finite bound over immutable world-space vertices. Bound
   the scalar screen rejector's rounding allowance for any three of them.
   Extra slack covers float evaluation of this bound. Nonfinite/uncertain
   distances cannot certify rejection and still reach the original clipper. */
static float city_partial_screen_margin(const StageBatchBound *bound,const float planes[6][4])
{
    float bx=fabsf(bound->cx)+bound->r,by=fabsf(bound->cy)+bound->r,bz=fabsf(bound->cz)+bound->r;
    float margin=0;
    for(unsigned p=0;p<4;p++) {
        const float *q=planes[p];
        float scale=1.f+fabsf(q[3])+3.f*(fabsf(q[0])*bx+fabsf(q[1])*by+fabsf(q[2])*bz);
        float candidate=.1f+(64.f*FLT_EPSILON)*scale;
        if(!isfinite(candidate))return INFINITY;
        if(candidate>margin)margin=candidate;
    }
    return margin;
}
/* A partial plan certifies the easy index spans across moving views. Only
   its uncertain triangles revisit current guard planes and the clipper.
   Classify only the distinct vertices used by those uncertain spans, in
   one VFPU scope. Shared vertices no longer repeat the same plane tests
   for every triangle. Geometry/material order is unchanged. */
static void __attribute__((noinline)) draw_city_partial(Stage *s,const JgsBatch *batch,
    const float planes[6][4],const float guard[6][4],unsigned mask,const StageIndexRuns *plan)
{
    const JgsVert *vertices=stage_batch_vertices(s,batch);
    const unsigned short *indices=stage_batch_indices(s,batch);
    JgsVert clipped[192];unsigned used=0;
    StageIndexRuns runs={0};
    RenderMathScope math={0};
    unsigned char current_codes[CITY_PLAN_VERTICES];
    /* Current-view screen decisions live only for this batch. Shared
       vertices need one test even when several triangles cross the guard. */
    unsigned char screen_codes[CITY_PLAN_VERTICES];
    ClipMathPlanes screen_packed;float screen_margin=0;
    unsigned screen_ready=0,screen_loaded=0;
    const unsigned char *codes=city_plan_fresh_batch==batch ? city_plan_fresh_codes:current_codes;
    if(codes==current_codes) {
        ClipMathPlanes packed;clip_math_prepare(&packed,guard);
        memset(current_codes,0xff,batch->n_vert);
        render_math_scope_begin(&math);clip_math_load(&packed);
        for(unsigned r=0;r<plan->count;r++)if(plan->live_spans&(1u<<r)) {
            const StageIndexSpan *span=plan->span+r;
            for(unsigned j=span->first;j<span->first+span->count;j++) {
                unsigned index=indices[j];
                if(current_codes[index]==0xff) {
                    current_codes[index]=(unsigned char)clip_math_point_code(&packed,&vertices[index].x,mask);
                    profile.classified_vertices++;
                }
            }
        }
        render_math_scope_end(&math);
    }
    city_plan_fresh_batch=NULL;
    city_partial_work[0]++;city_partial_work[1]+=batch->n_idx/3;
    unsigned visited=0,inside=0,start=0;
    for(unsigned r=0;r<plan->count;r++) {
        const StageIndexSpan *span=plan->span+r;
        if(inside && start+inside!=span->first) {
            render_math_scope_end(&math);append_index_run(s,vertices,indices,&runs,start,inside);inside=0;
        }
        visited+=span->count/3;
        if(!(plan->live_spans&(1u<<r))) {
            render_math_scope_end(&math);
            if(used){draw_clipped(s,clipped,used);used=0;}
            if(inside){append_index_run(s,vertices,indices,&runs,start,inside);inside=0;}
            append_index_run(s,vertices,indices,&runs,span->first,span->count);
            profile.fast_triangles+=span->count/3;city_partial_work[2]+=span->count/3;
            continue;
        }
        for(unsigned j=span->first;j<span->first+span->count;j+=3) {
            unsigned ca=codes[indices[j]],cb=codes[indices[j+1]],cc=codes[indices[j+2]];
            profile.tested_triangles++;city_partial_work[3]++;
            if(!(ca|cb|cc)) {
                if(used){render_math_scope_end(&math);draw_clipped(s,clipped,used);used=0;}
                if(!inside)start=j;
                inside+=3;profile.fast_triangles++;continue;
            }
            if(inside){render_math_scope_end(&math);append_index_run(s,vertices,indices,&runs,start,inside);inside=0;}
            if(ca&cb&cc){profile.rejected_triangles++;continue;}
            const JgsVert *a=vertices+indices[j],*b=vertices+indices[j+1],*c=vertices+indices[j+2];
            profile.clipped_triangles++;
            if(clip_reject_enabled) {
                profile.clip_reject_tests++;
                if(!screen_ready) {
                    screen_margin=city_partial_screen_margin(s->batch_bounds+(batch-s->batch),planes);
                    memset(screen_codes,0xff,batch->n_vert);
                    clip_math_prepare(&screen_packed,planes);screen_ready=1;
                }
                unsigned common=15;
                for(unsigned k=0;k<3 && common;k++) {
                    unsigned index=indices[j+k];
                    if(screen_codes[index]==0xff) {
                        if(!math.active){render_math_scope_begin(&math);screen_loaded=0;}
                        if(!screen_loaded){clip_math_load(&screen_packed);screen_loaded=1;}
                        unsigned certificate=clip_math_point_certificate(&screen_packed,&vertices[index].x,screen_margin,15);
                        screen_codes[index]=(certificate&15u)&~(certificate>>6);
                    }
                    common&=screen_codes[index];
                }
                if(common) {
                    profile.clip_reject_hits++;continue;
                }
            }
            if(used+27>192) {
                render_math_scope_end(&math);draw_clipped(s,clipped,used);used=0;
            }
            if(!math.active)render_math_scope_begin(&math);
            JgsVert tri[3]={*a,*b,*c};unsigned vectors=0;
            unsigned emitted=skyclip_triangle_inner(tri,planes,clipped+used,&vectors);
            screen_loaded=0; /* Polygon clipping borrows the same VFPU registers. */
            city_partial_work[4]++;city_partial_work[5]+=emitted;
            if(emitted && runs.count) {
                render_math_scope_end(&math);flush_index_runs(s,vertices,indices,&runs);
            }
            used+=emitted;
        }
    }
    render_math_scope_end(&math);
    if(inside)append_index_run(s,vertices,indices,&runs,start,inside);
    flush_index_runs(s,vertices,indices,&runs);draw_clipped(s,clipped,used);
    profile.rejected_triangles+=batch->n_idx/3-visited;
}
