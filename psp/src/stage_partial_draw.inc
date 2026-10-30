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
    StageIndexRuns runs={0};ClipMathPlanes packed;clip_math_prepare(&packed,guard);
    RenderMathScope math={0};
    unsigned char codes[CITY_PLAN_VERTICES];
    memset(codes,0xff,batch->n_vert);
    render_math_scope_begin(&math);clip_math_load(&packed);
    for(unsigned r=0;r<plan->count;r++)if(plan->live_spans&(1u<<r)) {
        const StageIndexSpan *span=plan->span+r;
        for(unsigned j=span->first;j<span->first+span->count;j++) {
            unsigned index=indices[j];
            if(codes[index]==0xff) {
                codes[index]=(unsigned char)clip_math_point_code(&packed,&vertices[index].x,mask);
                profile.classified_vertices++;
            }
        }
    }
    render_math_scope_end(&math);
    StagePointReuse no_reuse={0};
    city_partial_work[0]++;city_partial_work[1]+=batch->n_idx/3;
    unsigned visited=0;
    for(unsigned r=0;r<plan->count;r++) {
        const StageIndexSpan *span=plan->span+r;
        visited+=span->count/3;
        if(!(plan->live_spans&(1u<<r))) {
            render_math_scope_end(&math);
            if(used){draw_clipped(s,clipped,used);used=0;}
            append_index_run(s,vertices,indices,&runs,span->first,span->count);
            profile.fast_triangles+=span->count/3;city_partial_work[2]+=span->count/3;
            continue;
        }
        for(unsigned j=span->first;j<span->first+span->count;j+=3) {
            const JgsVert *a=vertices+indices[j],*b=vertices+indices[j+1],*c=vertices+indices[j+2];
            unsigned ca=codes[indices[j]],cb=codes[indices[j+1]],cc=codes[indices[j+2]];
            profile.tested_triangles++;city_partial_work[3]++;
            if(!(ca|cb|cc)) {
                render_math_scope_end(&math);
                if(used){draw_clipped(s,clipped,used);used=0;}
                append_index_run(s,vertices,indices,&runs,j,3);profile.fast_triangles++;continue;
            }
            if(ca&cb&cc){profile.rejected_triangles++;continue;}
            profile.clipped_triangles++;
            if(clip_reject_enabled) {
                profile.clip_reject_tests++;
                if(stage_triangle_trivially_outside(a,b,c,planes,&no_reuse,j/3)) {
                    profile.clip_reject_hits++;continue;
                }
            }
            if(used+27>192) {
                render_math_scope_end(&math);draw_clipped(s,clipped,used);used=0;
            }
            if(!math.active)render_math_scope_begin(&math);
            JgsVert tri[3]={*a,*b,*c};unsigned vectors=0;
            unsigned emitted=skyclip_triangle_inner(tri,planes,clipped+used,&vectors);
            city_partial_work[4]++;city_partial_work[5]+=emitted;
            if(emitted && runs.count) {
                render_math_scope_end(&math);flush_index_runs(s,vertices,indices,&runs);
            }
            used+=emitted;
        }
    }
    render_math_scope_end(&math);
    flush_index_runs(s,vertices,indices,&runs);draw_clipped(s,clipped,used);
    profile.rejected_triangles+=batch->n_idx/3-visited;
}
