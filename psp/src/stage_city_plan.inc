/* Reuse complete indexed city draw decisions across moving cameras. The
   stored object is a CPU recipe (source index spans), never clipped vertices
   or a transient GE pointer. Every hit proves the current planes remain
   within the recipe's conservative half-space margin at EVERY batch vertex.
   Uncertain triangles keep the original clipper. No approximation/LOD. */
#define CITY_PLAN_SLOTS 192u
#define CITY_PLAN_WAYS 3u
#define CITY_PLAN_SPANS 16u
#define CITY_PLAN_VIEWS 64u
#define CITY_PLAN_VERTICES 1024u
#define CITY_PLAN_VALID 0x100u
typedef struct {
    const JgsBatch *batch;
    struct {unsigned short first,count;} span[CITY_PLAN_SPANS];
    unsigned stamp,last,flags,anchor;
    unsigned short count,indices,live;
} CityPlan;
/* All recipes built at one view share the same 192 bytes of planes. The
   saved space holds more entries and twice as many spans per entry in
   the existing 32 KiB budget. An overwritten anchor invalidates its old
   recipes by generation; a slot number alone is never a reuse proof. */
typedef struct {
    float guard[6][4],view[6][4];
    unsigned generation;
} CityPlanView;
static CityPlan city_plans[CITY_PLAN_SLOTS];
static CityPlanView city_plan_views[CITY_PLAN_VIEWS];
static const Stage *city_plan_owner;
static unsigned city_plan_frame,city_plan_budget,city_plan_work[6],city_plan_view_generation;
static int city_plan_enabled=JGR_CITY_PLAN_PROBE;
static int city_partial_enabled=JGR_CITY_PARTIAL;
static unsigned city_partial_work[6];
typedef char CityPlanBudget[(sizeof city_plans+sizeof city_plan_views+128u<=STAGE_CITY_PLAN_BYTES)?1:-1];
void stage_city_plan_mode(int enabled){city_plan_enabled=!!enabled;}
void stage_city_plan_totals(unsigned out[6]){memcpy(out,city_plan_work,sizeof city_plan_work);}
static void stage_plan_clear(const Stage *s)
{
    if(!s || city_plan_owner==s) {
        city_plan_owner=NULL;city_plan_view_generation=0;
        memset(city_plans,0,sizeof city_plans);memset(city_plan_views,0,sizeof city_plan_views);
    }
}
static unsigned city_plan_anchor(const float guard[6][4],const float view[6][4])
{
    CityPlanView *v=city_plan_views+(city_plan_view_generation&(CITY_PLAN_VIEWS-1));
    if(city_plan_view_generation && !memcmp(v->guard,guard,sizeof v->guard) &&
       !memcmp(v->view,view,sizeof v->view))return city_plan_view_generation;
    if(!++city_plan_view_generation) {
        /* Prevent an ancient generation from aliasing after wraparound. */
        memset(city_plans,0,sizeof city_plans);city_plan_view_generation=1;
    }
    v=city_plan_views+(city_plan_view_generation&(CITY_PLAN_VIEWS-1));
    memcpy(v->guard,guard,sizeof v->guard);memcpy(v->view,view,sizeof v->view);
    v->generation=city_plan_view_generation;return v->generation;
}
void stage_partial_mode(int enabled)
{if(city_partial_enabled!=!!enabled){city_partial_enabled=!!enabled;stage_plan_clear(NULL);}}
void stage_partial_totals(unsigned out[6]){memcpy(out,city_partial_work,sizeof city_partial_work);}
static int city_plan_active(const Stage *s,const float planes[6][4])
{
    return city_plan_enabled && mesh_clipping && clip_reject_enabled &&
        stage_prepared.owner==s && planes==stage_prepared.planes;
}
/* Same bound proof as the existing point certificates, with half the
   margin reserved for subtraction, world-coordinate and GE rounding. */
static int city_plan_planes_valid(const StageBatchBound *b,const float old[6][4],
                                 const float now[6][4],unsigned mask,float margin)
{
    for(unsigned bits=mask;bits;bits&=bits-1) {
        unsigned p=(unsigned)__builtin_ctz(bits);const float *a=old[p],*q=now[p];
        float x=q[0]-a[0],y=q[1]-a[1],z=q[2]-a[2];
        float change=fabsf(x*b->cx+y*b->cy+z*b->cz+(q[3]-a[3]))+
            b->r*(fabsf(x)+fabsf(y)+fabsf(z));
        float error=.25f+2e-4f*(fabsf(b->cx)+fabsf(b->cy)+fabsf(b->cz)+
            3.f*b->r+fabsf(q[3])+fabsf(a[3]));
        if(!(change+error<margin*.5f))return 0;
    }
    return 1;
}
/* Cold work has a per-frame vertex budget and its own stack frame. A
   failed/expired recipe cannot repeatedly scan a near-plane batch every
   frame. The unchanged renderer is always available during the cooldown. */
static int __attribute__((noinline)) city_plan_build(CityPlan *plan,const Stage *s,
    const JgsBatch *b,const float view[6][4],const float guard[6][4],float margin,unsigned mask)
{
    const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b);
    unsigned short gc[CITY_PLAN_VERTICES],vc[CITY_PLAN_VERTICES];unsigned needs_view=0;
    ClipMathPlanes packed;RenderMathState math;
    for(unsigned i=0;i<b->n_vert;i++)
        if(!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z))return 0;
    clip_math_prepare(&packed,guard);render_math_begin(&math);clip_math_load(&packed);
    for(unsigned i=0;i<b->n_vert;i++) {
        gc[i]=(unsigned short)clip_math_point_certificate(&packed,&v[i].x,margin,mask);
        needs_view|=gc[i];
    }
    city_plan_work[3]+=b->n_vert;
    if(needs_view) {
        memset(vc,0xff,b->n_vert*sizeof *vc);
        clip_math_prepare(&packed,view);clip_math_load(&packed);
    }
    plan->count=plan->indices=0;unsigned rejected_planes=0,live_spans=0,certified=0,valid=0;
    for(unsigned i=0;i<b->n_idx;i+=3) {
        unsigned a=ix[i],c=ix[i+1],d=ix[i+2];
        if(a>=b->n_vert || c>=b->n_vert || d>=b->n_vert)goto finished;
        unsigned live=0;
        if((gc[a]|gc[c]|gc[d])==0) {
            certified++;
        } else {
            /* Screen certificates matter only for triangles not already
               certified inside the guard. Classify their distinct vertices
               lazily, under the same saved VFPU context, rather than doing
               a second plane pass over the entire batch. */
            unsigned vertex[3]={a,c,d};
            for(unsigned k=0;k<3;k++)if(vc[vertex[k]]==0xffffu) {
                vc[vertex[k]]=(unsigned short)clip_math_point_certificate(&packed,&v[vertex[k]].x,margin,63);
                city_plan_work[3]++;
            }
            unsigned outside=(vc[a]&vc[c]&vc[d]&63u)&~((vc[a]|vc[c]|vc[d])>>6);
            if(outside){rejected_planes|=outside&(~outside+1u);certified++;continue;}
            if(!city_partial_enabled)goto finished;
            live=1;
        }
        unsigned n=plan->count;
        if(n && plan->span[n-1].first+plan->span[n-1].count==i && ((live_spans>>(n-1))&1u)==live)
            plan->span[n-1].count+=3;
        else {
            if(n==CITY_PLAN_SPANS)goto finished;
            plan->span[n].first=(unsigned short)i;plan->span[n].count=3;plan->count++;
            live_spans|=live<<n;
        }
        plan->indices+=3;
    }
    /* No certificate means no scan was removed. Keep the original path. */
    if(live_spans && !certified)goto finished;
    plan->live=(unsigned short)live_spans;
    plan->flags=CITY_PLAN_VALID|rejected_planes|(mask<<16);valid=1;
finished:
    render_math_end(&math);return valid;
}
static int city_plan_runs(const Stage *s,const JgsBatch *b,const float view[6][4],
                          unsigned mask,StageIndexRuns *runs)
{
    if(!city_plan_active(s,view))return 0;
    /* The caller's current-frame bounds already proved every vertex safe.
       Sending these off-screen triangles is cheaper than re-pruning them on
       the CPU in this mode. GE output still contains all visible geometry. */
    if(!mask){runs->count=1;runs->indices=b->n_idx;runs->live_spans=0;runs->span[0]=(StageIndexSpan){0,b->n_idx};return 1;}
    if((mask&~63u) || !s->batch_bounds || !b->n_vert || b->n_vert>CITY_PLAN_VERTICES || !b->n_idx ||
       !group_batch_indices_valid(s,b))return 0;
    const StageBatchBound *bound=s->batch_bounds+(b-s->batch);
    if(!isfinite(bound->cx) || !isfinite(bound->cy) || !isfinite(bound->cz) ||
       !isfinite(bound->r) || bound->r<0)return 0;
    if(city_plan_owner!=s){stage_plan_clear(NULL);city_plan_owner=s;}
    city_plan_work[0]++;
    unsigned set=((unsigned)(b-s->batch)*2654435761u)>>26;
    CityPlan *entry=NULL,*victim=city_plans+set*CITY_PLAN_WAYS;
    for(unsigned i=0;i<CITY_PLAN_WAYS;i++) {
        CityPlan *e=city_plans+set*CITY_PLAN_WAYS+i;
        if(e->batch==b){entry=e;break;}
        if(!e->batch || (victim->batch && e->last<victim->last))victim=e;
    }
    const float (*guard)[4]=stage_prepared.guard;float margin=32.f+.05f*bound->r;
    const CityPlanView *anchor=entry ? city_plan_views+(entry->anchor&(CITY_PLAN_VIEWS-1)):NULL;
    int anchored=anchor && entry->anchor && anchor->generation==entry->anchor;
    if(entry)entry->last=city_plan_frame;
    if(anchored && (entry->flags&CITY_PLAN_VALID) && !(mask&~(entry->flags>>16)) &&
       city_plan_planes_valid(bound,anchor->guard,guard,mask,margin) &&
       city_plan_planes_valid(bound,anchor->view,view,entry->flags&63u,margin)) {
        city_plan_work[1]++;
    } else {
        /* Rapid turns must not turn a saved scan into repeated recompiles.
           stamp records compilation, not reuse; expiry falls back for at
           least 16 frames before spending the bounded build budget again. */
        if(entry && city_plan_frame-entry->stamp<16)return 0;
        /* A failed build is not a proof that a nearby view also fails.
           Keep exact-view failures, but retry changed views after at most
           60 frames so approaching a spot can converge without a mode reset. */
        if(anchored && !(entry->flags&CITY_PLAN_VALID) &&
           ((!memcmp(anchor->guard,guard,sizeof anchor->guard) && !memcmp(anchor->view,view,sizeof anchor->view)) ||
            (city_plan_frame-entry->stamp<60 && city_plan_planes_valid(bound,anchor->guard,guard,63,margin*8) &&
             city_plan_planes_valid(bound,anchor->view,view,63,margin*8))))return 0;
        if(b->n_vert>city_plan_budget)return 0;
        for(unsigned p=0;p<6;p++)for(unsigned k=0;k<4;k++)
            if(!isfinite(guard[p][k]) || !isfinite(view[p][k]))return 0;
        if(!entry)entry=victim;
        unsigned generation=city_plan_anchor(guard,view);
        entry->batch=b;entry->stamp=entry->last=city_plan_frame;entry->flags=0;entry->anchor=generation;
        city_plan_budget-=b->n_vert;city_plan_work[2]++;
        if(!city_plan_build(entry,s,b,view,guard,margin,mask)){city_plan_work[5]++;return 0;}
    }
    runs->count=entry->count;runs->indices=entry->indices;
    runs->live_spans=entry->live;
    for(unsigned i=0;i<entry->count;i++)runs->span[i]=(StageIndexSpan){entry->span[i].first,entry->span[i].count};
    city_plan_work[4]+=entry->indices;return runs->live_spans ? 2:1;
}
