/* Final current-frame admission, after occlusion and guard refinement.
   These are CPU records, not retained GE pointers. Overflow keeps the old
   traversal for both passes; no partial list can drop city geometry. */
static int stage_draw_list_append(unsigned pass,unsigned index,unsigned mask,unsigned flags)
{
    if(stage_prepared.draw_count[0]+stage_prepared.draw_count[1]==STAGE_DRAW_ENTRIES)return 0;
    unsigned at=stage_prepared.draw_count[pass]++;
    if(pass)at=STAGE_DRAW_ENTRIES-1-at;
    stage_prepared.draw[at]=(StageDrawEntry){(unsigned short)index,(unsigned char)mask,(unsigned char)flags};
    return 1;
}
static inline __attribute__((always_inline)) int stage_draw_list_batch(const Stage *s,unsigned i,unsigned b,unsigned mask,int refined,unsigned passes,unsigned *seen)
{
    const JgsObj *o=s->obj+i;
    if(stage_tour_hidden(s,o,s->batch+b))return 1;
    if(b>=stage_prepared.batch_capacity && stage_distance_batch(s,i,b))return 1;
    int tight=s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f;
    int bm=(int)mask;
    if(b<stage_prepared.batch_capacity) {
        int cached=stage_batch_masks()[b];if(cached<0)return 1;
        if(refined || tight)bm=cached;
    } else if(tight) {
        /* Large cities append rigid instances/materials beyond the
           bounded mask array. Resolve their old fallback once when
           assembling the list instead of excluding the whole bank. */
        if(batch_clip_mask(stage_prepared.visible,s->batch_bounds+b)<0)return 1;
        if(mask)bm=batch_clip_mask(stage_prepared.guard,s->batch_bounds+b);
        if(bm<0)return 1;
    }
    unsigned pass=(unsigned)stage_batch_alpha(s,s->batch+b),bit=1u<<pass;
    if(!(passes&bit))return 1;
    unsigned flags=(*seen&bit ? 0:STAGE_DRAW_OBJECT)|((o->flags&JGS_O_FAR) ? STAGE_DRAW_FAR:0);
    flags|=stage_tour_material(s,o,s->batch+b,(int)pass);
    if(!stage_draw_list_append(pass,b,(unsigned)bm,flags))return 0;
    *seen|=bit;
    return 1;
}
static void stage_prepare_draw_lists(const Stage *s)
{
    stage_prepared.draw_valid=0;stage_prepared.draw_count[0]=stage_prepared.draw_count[1]=0;
    if(!visible_list_enabled || !stage_prepared.visible_valid ||
       s->h->n_obj>STAGE_VISIBILITY_CACHE || s->h->n_batch>65536u)return;
#ifdef JGR_STAGE_GROUPING
    if(texture_grouping_enabled)return;
#endif
    int refined=!stage_prepared.cullmode && stage_visibility_boxes(s)!=NULL;
    for(unsigned at=0;at<stage_prepared.visible_count;at++) {
        unsigned i=stage_prepared.visible_objects[at];const JgsObj *o=s->obj+i;
        unsigned mask=(unsigned)stage_prepared.masks[i];
        if(o->flags&JGS_O_INSTANCE) {
            if(stage_tour_hidden(s,o,NULL))continue;
            /* Even an empty instance pass ends a decal run in the original
               traversal. Keep that barrier and its model/state adapter. */
            for(unsigned pass=0;pass<2;pass++)
                if(!stage_draw_list_append(pass,i,mask,STAGE_DRAW_INSTANCE|((o->flags&JGS_O_FAR) ? STAGE_DRAW_FAR:0)))return;
            continue;
        }
        unsigned passes=s->object_passes ? (s->object_passes[i]>>2)&3u:3u,seen=0;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {
            if(!stage_draw_list_batch(s,i,b,mask,refined,passes,&seen))return;
        }
    }
    stage_prepared.draw_valid=1;
}
/* Only ordered, disjoint batch ranges may be emitted while refining: a
   later shared-range object could otherwise change an earlier entry's mask.
   stage_visibility_load verified this property before exposing boxes. */
static void stage_finish_preparation(const Stage *s)
{
    const StageBox *boxes=!stage_prepared.cullmode ? stage_visibility_boxes(s):NULL;
    int fuse=boxes && visible_list_enabled && s->h->n_obj<=STAGE_VISIBILITY_CACHE && s->h->n_batch<=65536u;
#ifdef JGR_STAGE_GROUPING
    if(texture_grouping_enabled)fuse=0;
#endif
    if(!fuse) {
        stage_finish_guard_masks(s);stage_prepare_visible_list(s);stage_prepare_draw_lists(s);return;
    }
    unsigned input_count=stage_prepared.visible_valid ? stage_prepared.visible_count:s->h->n_obj;
    int compact=stage_prepared.visible_valid,draw_ok=1,visible_ok=1;
    unsigned survivors=0;
    stage_prepared.draw_valid=0;stage_prepared.draw_count[0]=stage_prepared.draw_count[1]=0;
    ClipMathPlanes packed;RenderMathState state;int loaded=0;
    for(unsigned at=0;at<input_count;at++) {
        unsigned i=compact ? stage_prepared.visible_objects[at]:at;
        int old=stage_prepared.masks[i];if(old<0)continue;
        if(survivors<STAGE_VISIBLE_OBJECTS)stage_prepared.visible_objects[survivors++]=(unsigned short)i;
        else {visible_ok=0;draw_ok=0;}
        unsigned mask=(unsigned)old;
        if(mask) {
            if(!loaded){clip_math_prepare(&packed,stage_prepared.guard);render_math_begin(&state);clip_math_load(&packed);loaded=1;}
            mask=clip_math_box_guard(&packed,boxes[i].center,boxes[i].extent,mask);
        }
        stage_prepared.masks[i]=(signed char)mask;
        unsigned cleared=(unsigned)old&~mask,seen=0;const JgsObj *o=s->obj+i;
        unsigned passes=s->object_passes ? (s->object_passes[i]>>2)&3u:3u;
        if(draw_ok && (o->flags&JGS_O_INSTANCE) && !stage_tour_hidden(s,o,NULL))
            for(unsigned pass=0;pass<2;pass++)
                if(!stage_draw_list_append(pass,i,mask,STAGE_DRAW_INSTANCE|((o->flags&JGS_O_FAR) ? STAGE_DRAW_FAR:0))){draw_ok=0;break;}
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {
            if(b<stage_prepared.batch_capacity) {
                int bm=stage_batch_masks()[b];if(bm<0)continue;
                if(bm&STAGE_GUARD_PENDING) {
                    if(!loaded){clip_math_prepare(&packed,stage_prepared.guard);render_math_begin(&state);clip_math_load(&packed);loaded=1;}
                    bm=clip_math_sphere_mask(&packed,s->batch_bounds+b,s->batch_bounds[b].r);
                }
                if(bm>=0) {
                    bm&=~cleared;
                    if(bm && !(o->flags&JGS_O_INSTANCE) && visibility_batch_extents && b<visibility_batch_count) {
                        if(!loaded){clip_math_prepare(&packed,stage_prepared.guard);render_math_begin(&state);clip_math_load(&packed);loaded=1;}
                        const StageBatchBound *bound=s->batch_bounds+b;
                        const float center[3]={bound->cx,bound->cy,bound->cz};
                        bm=(int)clip_math_box_guard(&packed,center,visibility_batch_extents[b],(unsigned)bm);
                    }
                }
                stage_batch_masks()[b]=(signed char)bm;
            }
            if(draw_ok && !(o->flags&JGS_O_INSTANCE) && !stage_draw_list_batch(s,i,b,mask,1,passes,&seen))draw_ok=0;
        }
    }
    if(loaded)render_math_end(&state);
    stage_prepared.visible_valid=visible_ok;stage_prepared.visible_count=visible_ok ? survivors:0;
    if(visible_ok)profile.city_list_objects+=survivors;
    else stage_prepared.draw_count[0]=stage_prepared.draw_count[1]=0;
    stage_prepared.draw_valid=draw_ok;
}
static void draw_pass(Stage *s,const float visible[6][4],const float planes[6][4],const float guard[6][4],
                      const float clip[16],int cullmode,int pass,signed char *visibility,const signed char *batch_visibility)
{
    if(!stage_prepared.draw_valid || !visible_list_enabled) {
        draw_pass_scan(s,visible,planes,guard,clip,cullmode,pass,visibility,batch_visibility);return;
    }
#ifdef JGR_STAGE_GROUPING
    if(texture_grouping_enabled) {
        draw_pass_scan(s,visible,planes,guard,clip,cullmode,pass,visibility,batch_visibility);return;
    }
#endif
    int texture=-1,two=-1;unsigned depth_bias=0;int blend_dst=GU_ONE_MINUS_SRC_ALPHA;
    sceGuEnable(GU_TEXTURE_2D);
    profile.city_object_visits+=stage_prepared.visible_count;
    const StageChainCache *chains=stage_chain_prepare(s,pass,cullmode,planes);unsigned chain_cursor=0;
#if JGR_CITY_CHAIN_PROBE
    const unsigned sample_batches=ge_schedule_hotspot_active;
#endif
    for(unsigned at=0;at<stage_prepared.draw_count[pass];at++) {
        unsigned covered=stage_chain_draw(s,chains,&chain_cursor,at,&texture,&two);
        if(covered){at+=covered-1;continue;}
        const StageDrawEntry *entry=stage_prepared.draw+(pass ? STAGE_DRAW_ENTRIES-1-at:at);
        if(!savings_probe_city_draw(!!(entry->flags&STAGE_DRAW_FAR),pass))continue;
        if(!(entry->flags&STAGE_DRAW_INSTANCE) &&
           !savings_probe_far_texture(!!(entry->flags&STAGE_DRAW_FAR),
               s->batch[entry->index].flags&JGS_B_NOTEX ? -1:s->batch[entry->index].tex))continue;
        STAGE_TOUR_SELECT(entry->flags);
        STAGE_GEOMETRY_SCOPE(s,entry->flags&STAGE_DRAW_FAR);
        unsigned joined=stage_far_batch_draw(s,at,pass,cullmode,planes,&texture,&two,&depth_bias);
        if(joined){at+=joined-1;continue;}
#if JGR_CITY_CHAIN_PROBE
        GeCityBatchSample batch_sample __attribute__((cleanup(ge_schedule_batch_close)))=sample_batches ?
            ge_schedule_batch_begin(entry->index|((unsigned)pass<<16)|((!!(entry->flags&STAGE_DRAW_INSTANCE))<<17),
                entry->mask,(entry->flags&STAGE_DRAW_INSTANCE) ? 0:s->batch[entry->index].n_idx/3):(GeCityBatchSample){0};
#endif
        if(entry->flags&STAGE_DRAW_INSTANCE) {
            stage_decal_end(depth_bias);depth_bias=0;stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
            stage_draw_shared_object(s,entry->index,clip,entry->mask,pass,cullmode,&texture,&two);continue;
        }
        const JgsBatch *b=s->batch+entry->index;
        if(entry->flags&STAGE_DRAW_OBJECT)s->drawn_obj++;
        if(pass){stage_decal_apply(s,b,&depth_bias);stage_blend_dst(stage_city_blend_dst(s,b),&blend_dst);}
        int batch_cull=depth_bias==STAGE_ROOF_DEPTH_BIAS ? 2:cullmode;
        if(draw_cached_material(s,b,entry->mask,batch_cull,&texture,&two,planes))continue;
        {CITY_SCOPE(s,CITY_MATERIAL);
        if((b->flags&JGS_B_NOTEX) || stage_flat || stage_tour_flat) {if(texture!=-2){sceGuDisable(GU_TEXTURE_2D);texture=-2;}}
        else {if(texture==-2)sceGuEnable(GU_TEXTURE_2D);stage_bind_material(s,stage_sampler_key(s,b),&texture);}
        int target=(b->flags&JGS_B_2SIDED) || batch_cull==0;
        if(target!=two){if(target)sceGuDisable(GU_CULL_FACE);else sceGuEnable(GU_CULL_FACE);two=target;}
        }
        draw_batch(s,b,planes,guard,entry->mask);
    }
    stage_decal_end(depth_bias);stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
}
