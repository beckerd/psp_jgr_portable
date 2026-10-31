/* Gameplay city cutoff in camera-forward world units, never a projection
   clip: crossing bounds retain their complete geometry. No new allocations,
   vertex scans, ME work or GPU fences. Sky and standalone props keep their
   own draw paths. The caller opts in only for the gameplay city. */
static struct {const Stage *owner;const unsigned char *base;float plane[4],absolute[3],limit;} city_distance;
static StageDistanceProfile distance_profile;
void stage_distance_totals(StageDistanceProfile *out){*out=distance_profile;}
void stage_draw_distance(Stage *s,float limit)
{
    if(!s)return;
    if(!isfinite(limit) || limit<0.f)limit=0.f;
    if(s->draw_forward_limit!=limit){s->draw_forward_limit=limit;stage_prepared_forget();}
}
static void stage_distance_prepare(const Stage *s,const float clip[16])
{
    city_distance.owner=s;city_distance.base=s->base;city_distance.limit=0;
    if(!(s->draw_forward_limit>0.f))return;
    /* Homogeneous W is camera depth. Normalize away projection scale;
       orthographic or malformed cameras fail open. */
    float length=sqrtf(clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14]);
    if(!(length>1e-6f) || !isfinite(length))return;
    for(unsigned k=0;k<4;k++) {
        city_distance.plane[k]=clip[12+k]/length;
        if(!isfinite(city_distance.plane[k]))return;
        if(k<3)city_distance.absolute[k]=fabsf(city_distance.plane[k]);
    }
    city_distance.limit=s->draw_forward_limit;distance_profile.frames++;
}
static int stage_distance_active(const Stage *s)
{return city_distance.owner==s && city_distance.base==s->base && s->draw_forward_limit>0.f && city_distance.limit>0.f;}
/* A negative result additionally certifies the ENTIRE bound on the near
   side of the distance cutoff. Zero remains uncertain, including malformed
   bounds. The original positive rejection test and rounding reserve stay
   unchanged; callers needing only rejection do not pay for containment. */
static int stage_distance_bound_result(const float center[3],float radius,const float *extent,int contained)
{
    float support=radius,depth=city_distance.plane[3],scale=fabsf(depth);
    if(extent) {
        support=0;
        for(unsigned k=0;k<3;k++) {
            if(!isfinite(extent[k]) || extent[k]<0.f)return 0;
            support+=city_distance.absolute[k]*extent[k];
        }
    }
    for(unsigned k=0;k<3;k++){float d=city_distance.plane[k]*center[k];depth+=d;scale+=fabsf(d);}
    if(!isfinite(depth) || !isfinite(support) || support<0.f)return 0;
    float margin=.1f+32.f*FLT_EPSILON*(1.f+scale+support+city_distance.limit);
    if(depth-support>city_distance.limit+margin)return 1;
    return contained && depth+support<city_distance.limit-margin ? -1:0;
}
static int stage_distance_bound(const float center[3],float radius,const float *extent)
{return stage_distance_bound_result(center,radius,extent,0);}
static int stage_distance_object_result(const Stage *s,unsigned i,int contained)
{
    if(!stage_distance_active(s))return 0;
    distance_profile.object_tests++;
    const JgsObj *o=s->obj+i;const StageBox *boxes=stage_visibility_boxes(s);
    const float center[3]={o->cx,o->cy,o->cz};
    /* Only geometry-bound world boxes supply an inherited inside decision.
       Missing/disabled metadata keeps the original sphere-only fallback. */
    int reject=boxes ? stage_distance_bound_result(boxes[i].center,o->r,boxes[i].extent,contained):
        stage_distance_bound(center,o->r,NULL);
    if(reject>0){distance_profile.objects_rejected++;distance_profile.avoided_batches+=o->n_batch;}
    return reject;
}
static int stage_distance_object(const Stage *s,unsigned i)
{return stage_distance_object_result(s,i,0);}
static int stage_distance_batch(const Stage *s,unsigned object,unsigned b)
{
    /* JGI batches are shared local geometry: the placement's world bound
       above is the safe rejection unit. Never treat local coordinates as
       world-space simply because this batch has a cached sphere. */
    if(!stage_distance_active(s) || !s->batch_bounds || (s->obj[object].flags&JGS_O_INSTANCE))return 0;
    distance_profile.batch_tests++;
    const StageBatchBound *bound=s->batch_bounds+b;const float *extent=NULL;
    const float center[3]={bound->cx,bound->cy,bound->cz};
    if(visibility_owner==s->base && visibility_batch_extents && b<visibility_batch_count)extent=visibility_batch_extents[b];
    int reject=stage_distance_bound(center,bound->r,extent);
    if(reject){distance_profile.batches_rejected++;distance_profile.avoided_batches++;}
    return reject;
}
static int stage_distance_surface(const Stage *s,const float points[][3],unsigned count)
{
    if(!stage_distance_active(s))return 1;
    /* Require the whole certified blocker patch on the retained side.
       This deliberately gives up straddling occluders rather than hiding
       geometry behind a surface whose supplying batch might be dropped. */
    for(unsigned i=0;i<count;i++) {
        float depth=city_distance.plane[3],scale=fabsf(depth);
        for(unsigned k=0;k<3;k++){float d=city_distance.plane[k]*points[i][k];depth+=d;scale+=fabsf(d);}
        float margin=.1f+32.f*FLT_EPSILON*(1.f+scale+city_distance.limit);
        if(!isfinite(depth) || depth>city_distance.limit-margin) {
            distance_profile.occluders_rejected++;return 0;
        }
    }
    return 1;
}
