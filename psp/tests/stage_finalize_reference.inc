/* Scalar, separate-pass finalization oracle from 2026-10-26. The draw
   record also preserves the owning object's distance-LOD classification. */
static unsigned stage_guard_box_inside_before(const float planes[6][4],const float center[3],
                                       const float extent[3],unsigned mask)
{
    for(unsigned k=0;k<3;k++)
        if(!isfinite(center[k]) || !isfinite(extent[k]) || extent[k]<0)return mask;
    for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
        const float *q=planes[p];
        float ax=q[0]*center[0],ay=q[1]*center[1],az=q[2]*center[2];
        float radius=fabsf(q[0])*extent[0]+fabsf(q[1])*extent[1]+fabsf(q[2])*extent[2];
        float distance=ax+ay+az+q[3];
        float margin=.1f+(32.f*FLT_EPSILON)*(1.f+fabsf(ax)+fabsf(ay)+fabsf(az)+fabsf(q[3])+radius);
        if(isfinite(distance) && isfinite(radius) && isfinite(margin) && distance-radius>margin)
            mask&=~(1u<<p);
    }
    return mask;
}

static void stage_finish_guard_masks_before(const Stage *s)
{
    unsigned count=stage_prepared.visible_valid ? stage_prepared.visible_count:
        (s->h->n_obj<STAGE_VISIBILITY_CACHE ? s->h->n_obj:STAGE_VISIBILITY_CACHE);
    const StageBox *boxes=!stage_prepared.cullmode ? stage_visibility_boxes(s):NULL;
    ClipMathPlanes packed;RenderMathState state;int loaded=0;
    for(unsigned at=0;at<count;at++) { finish_work.old_objects++;
        unsigned i=stage_prepared.visible_valid ? stage_prepared.visible_objects[at]:at;
        int old=stage_prepared.masks[i];if(old<0)continue;
        unsigned mask=(unsigned)old;
        if(mask && boxes)mask=stage_guard_box_inside_before(stage_prepared.guard,boxes[i].center,boxes[i].extent,mask);
        stage_prepared.masks[i]=(signed char)mask;
        unsigned cleared=(unsigned)old&~mask;const JgsObj *o=s->obj+i;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<stage_prepared.batch_capacity;b++) { finish_work.old_batches++;
            int bm=stage_batch_masks()[b];if(bm<0)continue;
            if(bm&STAGE_GUARD_PENDING) {
                if(!loaded){clip_math_prepare(&packed,stage_prepared.guard);render_math_begin(&state);clip_math_load(&packed);loaded=1;}
                bm=clip_math_sphere_mask(&packed,s->batch_bounds+b,s->batch_bounds[b].r);
            }
            if(bm>=0) {
                bm&=~cleared;
                if(bm && boxes && !(o->flags&JGS_O_INSTANCE) && visibility_batch_extents && b<visibility_batch_count) {
                    const StageBatchBound *bound=s->batch_bounds+b;
                    float center[3]={bound->cx,bound->cy,bound->cz};
                    bm=(int)stage_guard_box_inside_before(stage_prepared.guard,center,visibility_batch_extents[b],(unsigned)bm);
                }
            }
            stage_batch_masks()[b]=(signed char)bm;
        }
    }
    if(loaded)render_math_end(&state);
}
static void stage_prepare_visible_list_before(const Stage *s)
{
    unsigned input_count=stage_prepared.visible_valid ? stage_prepared.visible_count:s->h->n_obj;
    int compact=stage_prepared.visible_valid;
    stage_prepared.visible_count=stage_prepared.visible_valid=0;
    if(!visible_list_enabled || s->h->n_obj>STAGE_VISIBILITY_CACHE)return;
    unsigned count=0;
    for(unsigned at=0;at<input_count;at++) { finish_work.old_objects++;
        unsigned i=compact ? stage_prepared.visible_objects[at]:at;
        if(stage_prepared.masks[i]<0)continue;
        if(count==STAGE_VISIBLE_OBJECTS)return;
        stage_prepared.visible_objects[count++]=(unsigned short)i;
    }
    stage_prepared.visible_count=count;stage_prepared.visible_valid=1;
    profile.city_list_objects+=count;
}
/* Final current-frame admission, after occlusion and guard refinement.
   These are CPU records, not retained GE pointers. Overflow keeps the old
   traversal for both passes; no partial list can drop city geometry. */
static int stage_draw_list_append_before(unsigned pass,unsigned index,unsigned mask,unsigned flags)
{
    if(stage_prepared.draw_count[0]+stage_prepared.draw_count[1]==STAGE_DRAW_ENTRIES)return 0;
    unsigned at=stage_prepared.draw_count[pass]++;
    if(pass)at=STAGE_DRAW_ENTRIES-1-at;
    stage_prepared.draw[at]=(StageDrawEntry){(unsigned short)index,(unsigned char)mask,(unsigned char)flags};
    return 1;
}
static void stage_prepare_draw_lists_before(const Stage *s)
{
    stage_prepared.draw_valid=0;stage_prepared.draw_count[0]=stage_prepared.draw_count[1]=0;
    if(!visible_list_enabled || !stage_prepared.visible_valid ||
       s->h->n_obj>STAGE_VISIBILITY_CACHE || s->h->n_batch>65536u)return;
#ifdef JGR_STAGE_GROUPING
    if(texture_grouping_enabled)return;
#endif
    int refined=!stage_prepared.cullmode && stage_visibility_boxes(s)!=NULL;
    for(unsigned at=0;at<stage_prepared.visible_count;at++) { finish_work.old_objects++;
        unsigned i=stage_prepared.visible_objects[at];const JgsObj *o=s->obj+i;
        unsigned mask=(unsigned)stage_prepared.masks[i];
        unsigned lod=(o->flags&JGS_O_FAR) ? STAGE_DRAW_FAR:0;
        if(o->flags&JGS_O_INSTANCE) {
            /* Even an empty instance pass ends a decal run in the original
               traversal. Keep that barrier and its model/state adapter. */
            for(unsigned pass=0;pass<2;pass++)
                if(!stage_draw_list_append_before(pass,i,mask,lod|STAGE_DRAW_INSTANCE))return;
            continue;
        }
        unsigned passes=s->object_passes ? (s->object_passes[i]>>2)&3u:3u,seen=0;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) { finish_work.old_batches++;
            if(b>=stage_prepared.batch_capacity && stage_distance_batch(s,i,b))continue;
            int tight=s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f;
            int bm=(int)mask;
            if(b<stage_prepared.batch_capacity) {
                int cached=stage_batch_masks()[b];if(cached<0)continue;
                if(refined || tight)bm=cached;
            } else if(tight) {
                /* Large cities append rigid instances/materials beyond the
                   bounded mask array. Resolve their old fallback once when
                   assembling the list instead of excluding the whole bank. */
                if(batch_clip_mask(stage_prepared.visible,s->batch_bounds+b)<0)continue;
                if(mask)bm=batch_clip_mask(stage_prepared.guard,s->batch_bounds+b);
                if(bm<0)continue;
            }
            unsigned pass=(unsigned)stage_batch_alpha(s,s->batch+b),bit=1u<<pass;
            if(!(passes&bit))continue;
            if(!stage_draw_list_append_before(pass,b,(unsigned)bm,lod|((seen&bit) ? 0:STAGE_DRAW_OBJECT)))return;
            seen|=bit;
        }
    }
    stage_prepared.draw_valid=1;
}
