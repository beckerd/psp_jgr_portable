/* Guard-safe does not mean onscreen. Retain the original indexed vertices,
   but omit whole offscreen groups before the GE fetches/transforms them.
   This is a current-camera decision, never a stationary-frame cache.
   Only the city world-space planes qualify: shared/local props keep their
   existing path. Bounds are the already resident, load-time clip groups. */
static int stage_screen_runs(Stage *s,const JgsBatch *b,const float planes[6][4],StageIndexRuns *runs)
{
    if(ge_schedule_city_direct() || city_plan_active(s,planes))return 0;
    if(!screen_group_reject || !clip_reject_enabled || !mesh_clipping ||
       stage_prepared.owner!=s || planes!=stage_prepared.planes || !s->clip_groups)return 0;
    unsigned bi=(unsigned)(b-s->batch),entry=s->clip_groups[bi];if(entry==~0u)return 0;
    unsigned ref=reference_group_count(s,b),step=STAGE_CLIP_GROUP_INDICES;
    const StageBatchBound *groups=s->group_bounds+(entry&~STAGE_CLIP_REFINED),*coarse=NULL;
    if(refined_clipping && (entry&STAGE_CLIP_REFINED)) {
        if(ref)coarse=groups;
        groups+=ref;step=96;
    } else if(!ref)return 0;
    CITY_SCOPE(s,CITY_GEOMETRY);
    ClipMathPlanes local;const ClipMathPlanes *packed=stage_draw_planes(planes,&local);
    RenderMathState math;render_math_begin(&math);clip_math_load(packed);
    runs->count=runs->indices=0;
    if(s->batch_bounds) {
        const StageBatchBound *bound=s->batch_bounds+bi;
        float radius=stage_screen_radius(bound);
        if(isfinite(radius) && radius>=0) {
            profile.mesh_bound_tests++;
            int mask=clip_math_sphere_mask(packed,&bound->cx,radius);
            if(mask<=0) {
                render_math_end(&math);
                if(mask<0){profile.rejected_triangles+=b->n_idx/3;return 1;}
                return 0;
            }
        }
    }
    unsigned count=(b->n_idx+step-1)/step,rejected=0;
    for(unsigned i=0;i<count;) {
        unsigned end=i+1;int visible=1,decided=0;
        if(coarse && !(i&1)) {
            int mask=stage_screen_group_mask(s,packed,coarse+i/2);
            if(mask<=0){visible=mask==0;decided=1;end=i+2;if(end>count)end=count;}
        }
        if(!decided) {
            visible=stage_screen_group_mask(s,packed,groups+i)>=0;
        }
        unsigned first=i*step,last=end*step;if(last>b->n_idx)last=b->n_idx;
        if(visible) {
            if(runs->count && runs->span[runs->count-1].first+runs->span[runs->count-1].count==first)
                runs->span[runs->count-1].count+=last-first;
            else {
                /* Never trade one original draw for unbounded extra draws
                   or allocations. Overflow simply retains the whole batch. */
                if(runs->count==32){render_math_end(&math);return 0;}
                runs->span[runs->count++]=(StageIndexSpan){first,last-first};
            }
            runs->indices+=last-first;
        } else rejected+=end-i;
        i=end;
    }
    render_math_end(&math);
    if(runs->indices==b->n_idx || (runs->count>1 && (!fragment_batching || runs->indices>8190 ||
       fragment_index_bytes+((runs->indices*2+15u)&~15u)>64u*1024u)))return 0;
    profile.rejected_groups+=rejected;profile.rejected_triangles+=(b->n_idx-runs->indices)/3;
    return 1;
}
