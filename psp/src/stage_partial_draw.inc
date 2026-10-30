/* A partial plan certifies the easy index spans across moving views. Only
   its uncertain triangles revisit current guard planes and the clipper.
   This small path has no group traversal, point-cache bookkeeping or full
   batch classification prepass. Geometry/material order is unchanged. */
static void __attribute__((noinline)) draw_city_partial(Stage *s,const JgsBatch *batch,
    const float planes[6][4],const float guard[6][4],unsigned mask,const StageIndexRuns *plan)
{
    const JgsVert *vertices=stage_batch_vertices(s,batch);
    const unsigned short *indices=stage_batch_indices(s,batch);
    JgsVert clipped[192];unsigned used=0;
    StageIndexRuns runs={0};ClipMathPlanes packed;clip_math_prepare(&packed,guard);
    RenderMathScope math={0};unsigned loaded=0;
    StagePointReuse no_reuse={0};
    city_partial_work[0]++;city_partial_work[1]+=batch->n_idx/3;
    unsigned visited=0;
    for(unsigned r=0;r<plan->count;r++) {
        const StageIndexSpan *span=plan->span+r;
        visited+=span->count/3;
        if(!(plan->live_spans&(1u<<r))) {
            render_math_scope_end(&math);loaded=0;
            if(used){draw_clipped(s,clipped,used);used=0;}
            append_index_run(s,vertices,indices,&runs,span->first,span->count);
            profile.fast_triangles+=span->count/3;city_partial_work[2]+=span->count/3;
            continue;
        }
        for(unsigned j=span->first;j<span->first+span->count;j+=3) {
            if(!math.active){render_math_scope_begin(&math);loaded=0;}
            if(!loaded){clip_math_load(&packed);loaded=1;}
            const JgsVert *a=vertices+indices[j],*b=vertices+indices[j+1],*c=vertices+indices[j+2];
            unsigned ca=clip_math_point_code(&packed,&a->x,mask),cb=clip_math_point_code(&packed,&b->x,mask),cc=clip_math_point_code(&packed,&c->x,mask);
            profile.tested_triangles++;profile.classified_vertices+=3;city_partial_work[3]++;
            if(!(ca|cb|cc)) {
                render_math_scope_end(&math);loaded=0;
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
                render_math_scope_end(&math);loaded=0;draw_clipped(s,clipped,used);used=0;
                render_math_scope_begin(&math);
            }
            JgsVert tri[3]={*a,*b,*c};unsigned vectors=0;
            unsigned emitted=skyclip_triangle_inner(tri,planes,clipped+used,&vectors);loaded=0;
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
