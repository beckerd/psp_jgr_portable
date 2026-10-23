/* Frozen pre-optimization CPU preparation: output-equivalence oracle. */
static void prepare_visibility_reference(const Stage *s,const float visible[6][4],const float guard[6][4],
                               signed char *objects,signed char *batches)
{
    unsigned started=0,spheres=0;
#if defined(__PSP__) && JGR_DIAGNOSTICS
    started=sceKernelGetSystemTimeLow();
#endif
    unsigned count=s->h->n_obj<STAGE_VISIBILITY_CACHE ? s->h->n_obj:STAGE_VISIBILITY_CACHE;
    ClipMathPlanes p;RenderMathState state;render_math_begin(&state);
    clip_math_prepare(&p,visible);clip_math_load(&p);
    for(unsigned i=0;i<count;i++) {
        const JgsObj *o=s->obj+i;
        int sky=s->sky_explicit ? (o->flags&JGS_O_SKY):o->r>=1500.f;
        if(sky || !stage_render_object(s,o)){objects[i]=-1;continue;}
        objects[i]=clip_math_sphere_visible(&p,o,o->r) ? 0:-1;spheres++;
        if(objects[i]<0)continue;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<STAGE_VISIBILITY_CACHE;b++) {
            batches[b]=0;
            if(s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f) {
                const StageBatchBound *q=s->batch_bounds+b;
                batches[b]=clip_math_sphere_visible(&p,q,q->r) ? 0:-1;spheres++;
            }
        }
    }
    clip_math_prepare(&p,guard);clip_math_load(&p);
    for(unsigned i=0;i<count;i++) {
        if(objects[i]<0)continue;
        const JgsObj *o=s->obj+i;
        objects[i]=(signed char)clip_math_sphere_mask(&p,o,o->r);spheres++;
        if(objects[i]<0)continue;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<STAGE_VISIBILITY_CACHE;b++) {
            if(batches[b]<0)continue;
            batches[b]=objects[i];
            if(objects[i] && s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f) {
                const StageBatchBound *q=s->batch_bounds+b;
                batches[b]=(signed char)clip_math_sphere_mask(&p,q,q->r);spheres++;
            }
        }
    }
    render_math_end(&state);
#if defined(__PSP__) && JGR_DIAGNOSTICS
    started=sceKernelGetSystemTimeLow()-started;
#endif
    vfpu_profile_visibility(started,spheres);
}

static void stage_prepare_visible_list_reference(const Stage *s)
{
    stage_prepared.visible_count=stage_prepared.visible_valid=0;
    if(!visible_list_enabled || s->h->n_obj>STAGE_VISIBILITY_CACHE)return;
    unsigned count=0;
    for(unsigned i=0;i<s->h->n_obj;i++)if(stage_prepared.objects[i]>=0) {
        if(count==STAGE_VISIBLE_OBJECTS)return;
        stage_prepared.visible_objects[count++]=(unsigned short)i;
    }
    stage_prepared.visible_count=count;stage_prepared.visible_valid=1;
    profile.city_list_objects+=count;
}

static void stage_visibility_apply_detail_reference(const Stage *s,const float planes[6][4],const float clip[16],
    signed char *visible,unsigned capacity,signed char *batch_visible,unsigned batch_capacity)
{
    if(!visibility_enabled || visibility_owner!=s->base || !s->base)return;
    unsigned started=0;
#if defined(__PSP__) && JGR_DIAGNOSTICS
    started=sceKernelGetSystemTimeLow();
#endif
    const StageVisibilityHeader *h=(const void *)visibility_arena;
    const StageBox *boxes=(const void *)(h+1);
    const StageOccluder *occluders=(const void *)(boxes+h->objects);
    const unsigned short *grid=(const void *)(occluders+h->occluders);
    const StageVisibilityGroup *groups=(const void *)(grid+h->grid_w*h->grid_h*64);
    const unsigned short *members=(const void *)(groups+h->groups);
    float *near_distance=(void *)(visibility_arena+STAGE_VISIBILITY_BYTES-h->objects*sizeof(float));
    unsigned count=h->objects<capacity ? h->objects:capacity;
    profile.visibility_frames++;
    unsigned batches=0,indices=0;
    for(unsigned i=0;i<count;i++)if(visible[i]>=0) {
        const StageBox *b=boxes+i;
        for(unsigned j=0;j<6;j++) {
            const float *p=planes[j];
            float radius=fabsf(p[0])*b->extent[0]+fabsf(p[1])*b->extent[1]+fabsf(p[2])*b->extent[2];
            if(visibility_dot(p,b->center)+p[3]+radius<-.1f) {
                visible[i]=-1;profile.box_rejected++;break;
            }
        }
        if(visible[i]>=0) {
            const JgsObj *o=s->obj+i;batches+=o->n_batch;
            for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)indices+=s->batch[b].n_idx;
        }
    }
    /* Kogane's large meshes are expensive even with fewer than 300
       materials. Skip only views light in both batches and geometry. */
    int world_occlusion=geometry_occlusion ? (batches>=64 || indices>=12288):batches>=300;
    if(!world_occlusion && !stage_prepared.building)goto done;
    float eye[3];if(!visibility_camera(clip,eye))goto done;
    if(world_occlusion && occlusion_backoff) {
        float moved=0;for(int k=0;k<3;k++){float d=eye[k]-occlusion_backoff_eye[k];moved+=d*d;}
        if(moved<16384.f){if(!stage_prepared.building)goto done;world_occlusion=0;}
        else occlusion_backoff=0;
    }
    int grid_x=(int)floorf(eye[0]*(1.f/512))-h->grid_x,grid_z=(int)floorf(eye[2]*(1.f/512))-h->grid_z;
    if((unsigned)grid_x>=h->grid_w || (unsigned)grid_z>=h->grid_h)goto done;
    const unsigned short *candidates=(const void *)(occluders+h->occluders);
    candidates+=(grid_z*h->grid_w+grid_x)*64;
    float depth_scale=visibility_dot(clip+8,clip+12)/visibility_dot(clip+12,clip+12);
    float depth_offset=visibility_dot(clip+8,eye)+clip[11];
    if(!(depth_offset<-.001f))goto done;
    for(int k=0;k<3;k++)if(fabsf(clip[8+k]-depth_scale*clip[12+k])>1e-4f)goto done;
    const StageOccluder *chosen[STAGE_ACTIVE_OCCLUDERS];float score[STAGE_ACTIVE_OCCLUDERS];unsigned used=0;
    float moved=0,turned=0;
    for(int k=0;k<3;k++) {
        float d=eye[k]-visibility_selection.eye[k];moved+=d*d;
        d=clip[12+k]-visibility_selection.forward[k];turned+=d*d;
    }
    int reuse=visibility_selection.valid && moved<1024.f && turned<.0025f;
    if(reuse) {
        used=visibility_selection.count;
        for(unsigned i=0;i<used;i++)chosen[i]=occluders+visibility_selection.ids[i];
    } else {
        profile.occlusion_searches++;
        ClipMathPlanes candidate_planes;RenderMathState candidate_state;
        clip_math_prepare(&candidate_planes,planes);render_math_begin(&candidate_state);clip_math_load(&candidate_planes);
        for(unsigned i=0;i<64;i++) {
            if(candidates[i]==65535)continue;
            const StageOccluder *o=occluders+candidates[i];
            if(visibility_visible_owner(o,visible,count)==count)continue;
            if(!clip_math_sphere_visible(&candidate_planes,o->center,o->radius))continue;
            float value=visibility_screen_score(o,clip);
            if(!(value>0) || !isfinite(value))continue;
            unsigned pos=used;if(pos==STAGE_ACTIVE_OCCLUDERS){pos--;if(value<=score[pos])continue;}
            if(used<STAGE_ACTIVE_OCCLUDERS)used++;
            while(pos && value>score[pos-1]){score[pos]=score[pos-1];chosen[pos]=chosen[pos-1];pos--;}
            score[pos]=value;chosen[pos]=o;
        }
        render_math_end(&candidate_state);
        visibility_selection.valid=1;visibility_selection.count=used;
        memset(visibility_selection.hidden_count,0,sizeof visibility_selection.hidden_count);
        memset(visibility_selection.batch_count,0,sizeof visibility_selection.batch_count);
        memcpy(visibility_selection.eye,eye,12);memcpy(visibility_selection.forward,clip+12,12);
        for(unsigned i=0;i<used;i++)visibility_selection.ids[i]=(unsigned)(chosen[i]-occluders);
    }
    StageOcclusionCone cones[STAGE_ACTIVE_OCCLUDERS];unsigned cone_id[STAGE_ACTIVE_OCCLUDERS],n=0;
    for(unsigned i=0;i<used;i++) {
        StageOccluder front;
        if(visibility_visible_owner(chosen[i],visible,count)==count)continue;
        if(plane_occlusion){if(!visibility_front_patch(chosen[i],clip,&front))continue;}
        else {front=*chosen[i];front.count=(unsigned short)visibility_corners(&front);}
        if(!visibility_cone(&front,eye,cones+n))continue;
        float far_w=0;unsigned j;
        for(j=0;j<front.count;j++) {
            float w=visibility_dot(clip+12,front.point[j])+clip[15];
            if(!(w>1.f) || visibility_dot(clip+8,front.point[j])+clip[11]+w<.1f)break;
            if(w>far_w)far_w=w;
        }
        if(j==front.count && (!plane_occlusion || visibility_depth_plane(cones+n,eye,clip,depth_offset))) {
            cones[n].far_w=far_w+.2f;cone_id[n++]=i;
        }
    }
    profile.occluders+=n;
    if(!world_occlusion) {
        visibility_publish_actors(s,occluders,chosen,cones,cone_id,n,visible,capacity,batch_visible,batch_capacity,depth_offset);
        goto done;
    }
    for(unsigned i=0;i<count;i++)if(visible[i]>=0) {
        const StageBox *box=boxes+i;
        float near_w=visibility_dot(clip+12,box->center)+clip[15]-.2f;
        for(int k=0;k<3;k++)near_w-=fabsf(clip[12+k])*box->extent[k];
        near_distance[i]=near_w;
    }
    ClipMathPlanes packed;RenderMathState state;render_math_begin(&state);
    for(unsigned j=0;j<n;j++) {
        float sides[6][4]={{0}};
        for(unsigned p=1;p<cones[j].count;p++)memcpy(sides[p-1],cones[j].plane[p],16);
        clip_math_prepare(&packed,sides);clip_math_load(&packed);
        /* Reuse only candidate identities, never a visibility result. A
           small camera change may reveal any of these boxes: retest its
           complete bounds and depth against the live cone before hiding it.
           Newly hidden objects can wait for the next candidate search. */
        unsigned slot=cone_id[j];
        if(reuse) {
            for(unsigned m=0;m<visibility_selection.hidden_count[slot];m++) {
                unsigned i=visibility_selection.hidden[slot][m];if(visible[i]<0)continue;
                const StageBox *box=boxes+i;float near_w=near_distance[i];
                if(!visibility_depth_inside(cones+j,box,near_w,depth_offset))continue;
                profile.occlusion_tests++;
                float margin=.02f+2e-5f*(fabsf(box->center[0])+fabsf(box->center[1])+fabsf(box->center[2]));
                if(clip_math_box_inside4(&packed,box->center,box->extent,margin,(1u<<(cones[j].count-1))-1)) {
                    visible[i]=-1;profile.occlusion_rejected++;
                }
            }
            if(plane_occlusion && batch_visible && visibility_batch_extents)for(unsigned m=0;m<visibility_selection.batch_count[slot];m++) {
                unsigned i=visibility_selection.batch[slot][m].object,b=visibility_selection.batch[slot][m].batch;
                if(i>=count || visible[i]<0 || b>=batch_capacity || batch_visible[b]<0)continue;
                if(visibility_batch_hidden(s,b,cones+j,&packed,clip,depth_offset))visibility_hide_batch(s,b,batch_visible);
            }
            continue;
        }
        for(unsigned g=0;g<h->groups;g++) {
            const StageVisibilityGroup *group=groups+g;
            if(!clip_math_sphere_visible(&packed,group->center,group->radius))continue;
            for(unsigned m=group->first;m<group->first+group->count;m++) {
                unsigned i=members[m];if(i>=count || visible[i]<0)continue;
                const StageBox *box=boxes+i;float near_w=near_distance[i];
                /* PSP depth is 16-bit and GEQUAL accepts ties: geometric
                   coverage alone is insufficient, even for an opaque wall. */
                profile.occlusion_tests++;
                float margin=.02f+2e-5f*(fabsf(box->center[0])+fabsf(box->center[1])+fabsf(box->center[2]));
                if(visibility_depth_inside(cones+j,box,near_w,depth_offset) &&
                   clip_math_box_inside4(&packed,box->center,box->extent,margin,(1u<<(cones[j].count-1))-1)) {
                    unsigned at=visibility_selection.hidden_count[slot];
                    if(at<STAGE_OCCLUSION_CANDIDATES) {
                        visibility_selection.hidden[slot][at]=i;visibility_selection.hidden_count[slot]++;
                        visible[i]=-1;profile.occlusion_rejected++;
                    }
                }
                if(visible[i]<0 || !plane_occlusion || !batch_visible || !visibility_batch_extents)continue;
                const JgsObj *object=s->obj+i;if(object->n_batch<2)continue;
#if STAGE_OCCLUSION_BATCH_PRUNING
                if(!visibility_object_overlap(cones+j,box,&packed,margin))continue;
#endif
                for(unsigned b=object->first_batch;b<object->first_batch+object->n_batch;b++) {
                    if(visibility_selection.batch_count[slot]>=STAGE_OCCLUSION_CANDIDATES)break;
                    /* Leave overlays/transparency on their existing path,
                       even if their supporting object is partly hidden. */
                    if(b>=batch_capacity || b>=visibility_batch_count || batch_visible[b]<0 || (s->batch[b].flags&JGS_B_ALPHA))continue;
                    if(!visibility_batch_hidden(s,b,cones+j,&packed,clip,depth_offset))continue;
                    unsigned at=visibility_selection.batch_count[slot]++;
                    visibility_selection.batch[slot][at].object=i;visibility_selection.batch[slot][at].batch=b;
                    visibility_hide_batch(s,b,batch_visible);
                }
            }
        }
    }
    render_math_end(&state);
    if(!reuse) {
        unsigned hidden_now=0;
        for(unsigned j=0;j<n;j++){unsigned slot=cone_id[j];hidden_now+=visibility_selection.hidden_count[slot]+visibility_selection.batch_count[slot];}
        if(hidden_now)occlusion_idle_searches=0;
        else if(++occlusion_idle_searches>=3){occlusion_backoff=1;memcpy(occlusion_backoff_eye,eye,12);occlusion_idle_searches=0;}
    }
    visibility_publish_actors(s,occluders,chosen,cones,cone_id,n,visible,capacity,batch_visible,batch_capacity,depth_offset);
done:
#if defined(__PSP__) && JGR_DIAGNOSTICS
    profile.visibility_us+=sceKernelGetSystemTimeLow()-started;
#else
    (void)started;
#endif
}

void stage_prepare_draw_reference(Stage *s,const float visible[6][4],const float clip[16],int cullmode)
{
    if(stage_prepared_matches(s,visible,clip,cullmode))return;
    stage_capture_forget();
    stage_prepared_forget();
    if(!s || !s->base || !s->h || !visible || !clip)return;
    stage_prepared.owner=s;stage_prepared.base=s->base;stage_prepared.cullmode=cullmode;
    stage_prepared.previous_special=source_render.previous_special;
    stage_prepared.pending=stage_prepared.building=1;
    memcpy(stage_prepared.visible,visible,sizeof stage_prepared.visible);
    memcpy(stage_prepared.clip,clip,sizeof stage_prepared.clip);
    clip_planes(clip,stage_prepared.planes,stage_prepared.guard);
    {CITY_SCOPE(s,CITY_SOURCE);stage_render_prepare(s);}
    /* Unused and source-rejected entries are explicitly invalid, including
       batches beyond a culled object. A published blocker must be submitted. */
    memset(stage_prepared.objects,-1,sizeof stage_prepared.objects);
    memset(stage_prepared.batches,-1,sizeof stage_prepared.batches);
    {CITY_SCOPE(s,CITY_FRUSTUM);prepare_visibility_reference(s,visible,stage_prepared.guard,stage_prepared.objects,stage_prepared.batches);}
    if(cullmode==0){CITY_SCOPE(s,CITY_OCCLUSION);stage_visibility_apply_detail_reference(s,visible,clip,stage_prepared.objects,STAGE_VISIBILITY_CACHE,
        stage_prepared.batches,STAGE_VISIBILITY_CACHE);}
    {CITY_SCOPE(s,CITY_TRAVERSAL);stage_prepare_visible_list_reference(s);}
    stage_prepared.building=0;stage_prepared.ready=1;
}
