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
    StageClipFans fans;fans.count=fans.corners=0;
    JgsVert clipped[192];unsigned used=0;
    StageIndexRuns runs={0};
    RenderMathScope math={0};
    unsigned char current_codes[CITY_PLAN_VERTICES];
    /* Current-view screen decisions live only for this batch. Shared
       vertices need one test even when several triangles cross the guard. */
    unsigned char screen_codes[CITY_PLAN_VERTICES];
    ClipMathPlanes screen_local;const ClipMathPlanes *screen_packed=NULL;float screen_margin=0;
    unsigned screen_ready=0,screen_loaded=0,batch_planes=64,required_planes=48;
    const unsigned char *codes=city_plan_fresh_batch==batch ? city_plan_fresh_codes:current_codes;
    if(codes==current_codes) {
        ClipMathPlanes local;const ClipMathPlanes *packed=stage_draw_planes(guard,&local);
        memset(current_codes,0xff,batch->n_vert);
        render_math_scope_begin(&math);clip_math_load(packed);
        for(unsigned r=0;r<plan->count;r++)if(plan->live_spans&(1u<<r)) {
            const StageIndexSpan *span=plan->span+r;
            for(unsigned j=span->first;j<span->first+span->count;j++) {
                unsigned index=indices[j];
                if(current_codes[index]==0xff) {
                    current_codes[index]=(unsigned char)clip_math_point_code(packed,&vertices[index].x,mask);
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
            if(used){draw_clipped(s,clipped,used,&fans);used=0;}
            if(inside){append_index_run(s,vertices,indices,&runs,start,inside);inside=0;}
            append_index_run(s,vertices,indices,&runs,span->first,span->count);
            profile.fast_triangles+=span->count/3;city_partial_work[2]+=span->count/3;
            continue;
        }
        for(unsigned j=span->first;j<span->first+span->count;j+=3) {
            unsigned ca=codes[indices[j]],cb=codes[indices[j+1]],cc=codes[indices[j+2]];
            profile.tested_triangles++;city_partial_work[3]++;
            if(!(ca|cb|cc)) {
                if(used){render_math_scope_end(&math);draw_clipped(s,clipped,used,&fans);used=0;}
                if(!inside)start=j;
                inside+=3;profile.fast_triangles++;continue;
            }
            if(inside){render_math_scope_end(&math);append_index_run(s,vertices,indices,&runs,start,inside);inside=0;}
            if(ca&cb&cc){profile.rejected_triangles++;continue;}
            const JgsVert *a=vertices+indices[j],*b=vertices+indices[j+1],*c=vertices+indices[j+2];
            profile.clipped_triangles++;
            unsigned clip_mask=63;
            if(clip_reject_enabled) {
                profile.clip_reject_tests++;
                if(!screen_ready) {
                    const StageBatchBound *bound=s->batch_bounds+(batch-s->batch);
                    screen_margin=city_partial_screen_margin(bound,planes);
                    if(!isfinite(screen_margin)){batch_planes=63;required_planes=63;}
                    memset(screen_codes,0xff,batch->n_vert);
                    screen_packed=stage_draw_planes(planes,&screen_local);screen_ready=1;
                }
                unsigned common=15;
                for(unsigned k=0;k<3 && common;k++) {
                    unsigned index=indices[j+k];
                    if(screen_codes[index]==0xff) {
                        if(!math.active){render_math_scope_begin(&math);screen_loaded=0;}
                        if(!screen_loaded){clip_math_load(screen_packed);screen_loaded=1;}
                        unsigned certificate=clip_math_point_certificate(screen_packed,&vertices[index].x,screen_margin,15);
                        unsigned outside=certificate&15u,uncertain=(certificate>>6)&15u;
                        screen_codes[index]=(unsigned char)((outside&~uncertain)|((outside|uncertain)<<4));
                    }
                    common&=screen_codes[index]&15u;
                }
                if(common) {
                    profile.clip_reject_hits++;continue;
                }
                if(batch_planes==64) {
                    const float *extent=stage_batch_proof_extent(s,batch);
                    batch_planes=63;
                    if(extent) {
                        const StageBatchBound *bound=s->batch_bounds+(batch-s->batch);
                        const float center[3]={bound->cx,bound->cy,bound->cz};
                        batch_planes=stage_guard_box_inside(planes,center,extent,63);
                    }
                }
                /* A cached positive distance clears a side only outside the
                   batch-wide numerical margin. An unexamined 0xff corner
                   keeps all side planes. The padded batch enclosure also
                   covers vertices generated by clipping the triangle. */
                clip_mask=batch_planes&(required_planes|((screen_codes[indices[j]]|
                    screen_codes[indices[j+1]]|screen_codes[indices[j+2]])>>4));
            }
            if(used+27>192) {
                render_math_scope_end(&math);draw_clipped(s,clipped,used,&fans);used=0;
            }
            if(!math.active)render_math_scope_begin(&math);
            JgsVert tri[3]={*a,*b,*c};unsigned vectors=0;
            unsigned emitted=skyclip_triangle_masked_inner(tri,planes,clip_mask,clipped+used,&vectors);
            emitted=stage_clip_keep_fan(&fans,clipped+used,emitted);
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
    flush_index_runs(s,vertices,indices,&runs);draw_clipped(s,clipped,used,&fans);
    profile.rejected_triangles+=batch->n_idx/3-visited;
}

/* A missing camera plan does not require the general prop/point-cache
   clipper. For bounded city batches, reuse the current-view partial drawer:
   one dense vertex-code pass, then the surviving index spans. This avoids
   allocating/refreshing point-cache pages, proving old planes, and recording
   future triangle runs while a turn keeps invalidating those decisions.
   Keep group rejection before classification, including the coarse bounds;
   neither hidden triangles nor their vertices need reach the dense pass.
   No result survives this draw and all uncertain triangles still clip. */
static int draw_city_current(Stage *s,const JgsBatch *batch,
    const float planes[6][4],const float guard[6][4],unsigned mask)
{
    /* Finite load-time batch bounds also certify every source index and
       position. Larger/unvalidated batches and local-space props retain
       the general clipper. The finest group contains 96 indices, so this
       limit fits even alternating decisions in the 32-span scratch. */
    if(!city_partial_enabled || !city_plan_active(s,planes) || !batch->n_vert ||
       batch->n_vert>CITY_PLAN_VERTICES || batch->n_idx>32u*96u ||
       !s->batch_bounds || !isfinite(s->batch_bounds[batch-s->batch].r) ||
       !group_batch_indices_valid(s,batch))return 0;
    StageIndexRuns direct={0};
    const StageBatchBound *groups=NULL,*coarse=NULL;
    unsigned step=STAGE_CLIP_GROUP_INDICES;
    if(s->clip_groups && s->clip_groups[batch-s->batch]!=~0u) {
        unsigned entry=s->clip_groups[batch-s->batch],ref=reference_group_count(s,batch);
        if(refined_clipping && (entry&STAGE_CLIP_REFINED)) {
            groups=s->group_bounds+(entry&~STAGE_CLIP_REFINED)+ref;step=96;
            if(ref)coarse=s->group_bounds+(entry&~STAGE_CLIP_REFINED);
        } else if(ref)groups=s->group_bounds+(entry&~STAGE_CLIP_REFINED);
    }
    if(!groups)direct=(StageIndexRuns){.span={{0,batch->n_idx}},.count=1,
        .indices=batch->n_idx,.live_spans=1};
    else {
        signed char masks[32];unsigned count=(batch->n_idx+step-1)/step;
        mesh_group_masks(s,guard,planes,groups,coarse,count,mask,masks);
        for(unsigned g=0;g<count;g++) {
            unsigned first=g*step,n=step;if(n>batch->n_idx-first)n=batch->n_idx-first;
            profile.tested_groups++;
            if(masks[g]<0){profile.rejected_groups++;continue;}
            unsigned live=(mask&(unsigned)masks[g])!=0,index=direct.count;
            if(!live)profile.accepted_groups++;
            if(index && direct.span[index-1].first+direct.span[index-1].count==first &&
               ((direct.live_spans>>(index-1))&1u)==live)direct.span[index-1].count+=n;
            else {
                direct.span[index]=(StageIndexSpan){first,n};direct.count++;
                direct.live_spans|=live<<index;
            }
            direct.indices+=n;
        }
    }
    draw_city_partial(s,batch,planes,guard,mask,&direct);return 1;
}
