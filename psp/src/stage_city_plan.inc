#include "stage_draw_planes.h"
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
#define CITY_PLAN_GUARDED 0x200u
typedef struct {
    const JgsBatch *batch;
    struct {unsigned short first,count;} span[CITY_PLAN_SPANS];
    unsigned stamp,last,flags,anchor;
    /* The old padding holds the distance from the guard anchor to an
       independently retained screen anchor. Both generations must be live. */
    unsigned short count,indices,live,screen_delta;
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
/* A newly built partial plan already classified this exact view. Its next
   draw consumes those outcodes directly; retained plans still classify the
   uncertain spans against the current camera. This scratch is never a
   cross-frame certificate or GE-visible storage. */
static unsigned char city_plan_fresh_codes[CITY_PLAN_VERTICES];
static const JgsBatch *city_plan_fresh_batch;
static const Stage *city_plan_owner;
static unsigned city_plan_frame,city_plan_budget,city_plan_work[6],city_plan_view_generation;
static unsigned repair_frame,repair_queries,repair_hits,repair_active;
static int city_plan_enabled=JGR_CITY_PLAN;
static int city_partial_enabled=JGR_CITY_PARTIAL;
static unsigned city_partial_work[6];
typedef char CityPlanBudget[(sizeof city_plans+sizeof city_plan_views+sizeof city_plan_fresh_codes+
    sizeof city_screen_packed+sizeof city_guard_packed+128u<=STAGE_CITY_PLAN_BYTES)?1:-1];
void stage_city_plan_mode(int enabled){city_plan_enabled=!!enabled;}
void stage_city_plan_totals(unsigned out[6]){memcpy(out,city_plan_work,sizeof city_plan_work);}
static void stage_plan_clear(const Stage *s)
{
    if(!s || city_plan_owner==s) {
        city_plan_owner=NULL;city_plan_view_generation=0;city_plan_fresh_batch=NULL;
        repair_frame=city_plan_frame;repair_queries=city_plan_work[0];repair_hits=city_plan_work[1];repair_active=0;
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
#include "stage_plane_proof.h"
/* Failed-build throttling remains symmetric: a different view may admit
   a recipe even when an existing certificate would remain safe. This is
   a retry policy, not a surviving visibility certificate: retain its old
   half-margin footprint so longer valid reuse cannot delay recovery. */
static int city_plan_planes_valid(const StageBatchBound *b,const float old[6][4],
                                 const float now[6][4],unsigned mask,float margin)
{return stage_plane_proof(b,old,now,mask,margin*.5f,0,NULL);}
/* Cold work has a per-frame vertex budget and its own stack frame. A
   failed/expired recipe cannot repeatedly scan a near-plane batch every
   frame. The unchanged renderer is always available during the cooldown. */
static int __attribute__((noinline)) city_plan_build(CityPlan *plan,const Stage *s,
    const JgsBatch *b,const float view[6][4],const float guard[6][4],float margin,unsigned mask)
{
    const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b);
    unsigned short gc[CITY_PLAN_VERTICES],vc[CITY_PLAN_VERTICES];unsigned needs_view=0;
    ClipMathPlanes local;const ClipMathPlanes *packed;RenderMathState math;
    /* Only the side planes expand for the GE guard. Equal near/far planes
       already have certificates in gc; planes absent from mask were proved
       inside by the caller's bounds. Keep the full path for other planes. */
    unsigned shared_depth=!memcmp(guard+4,view+4,2*sizeof guard[0]) ? 48u:0u;
    /* prepare_batch_bounds validated every static vertex at load time.
       city_plan_runs requires that finite bound; rebuilding a camera recipe
       need not repeat the immutable-position validation scan. */
    packed=stage_draw_planes(guard,&local);render_math_begin(&math);clip_math_load(packed);
    for(unsigned i=0;i<b->n_vert;i++) {
        gc[i]=(unsigned short)clip_math_point_certificate(packed,&v[i].x,margin,mask);
        city_plan_fresh_codes[i]=(unsigned char)(gc[i]&63u);
        needs_view|=gc[i];
    }
    city_plan_work[3]+=b->n_vert;
    if(needs_view) {
        memset(vc,0xff,b->n_vert*sizeof *vc);
        packed=stage_draw_planes(view,&local);clip_math_load(packed);
    }
    plan->count=plan->indices=0;unsigned rejected_planes=0,live_spans=0,certified=0,guarded=0,valid=0;
    for(unsigned i=0;i<b->n_idx;i+=3) {
        unsigned a=ix[i],c=ix[i+1],d=ix[i+2];
        if(a>=b->n_vert || c>=b->n_vert || d>=b->n_vert)goto finished;
        unsigned live=0;
        if((gc[a]|gc[c]|gc[d])==0) {
            certified++;guarded=CITY_PLAN_GUARDED;
        } else {
            /* Screen certificates matter only for triangles not already
               certified inside the guard. Classify their distinct vertices
               lazily, under the same saved VFPU context, rather than doing
               a second plane pass over the entire batch. */
            unsigned vertex[3]={a,c,d};
            for(unsigned k=0;k<3;k++)if(vc[vertex[k]]==0xffffu) {
                vc[vertex[k]]=(unsigned short)(clip_math_point_certificate(packed,&v[vertex[k]].x,margin,63u&~shared_depth) |
                    (gc[vertex[k]]&(shared_depth|(shared_depth<<6))));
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
    plan->flags=CITY_PLAN_VALID|guarded|rejected_planes|(mask<<16);valid=1;
finished:
    render_math_end(&math);return valid;
}
/* The screen proof still covers every omitted triangle. Refresh only the
   retained vertices' guard certificates: no hidden-geometry scan or second
   screen-plane pass. New spans own no geometry and preserve source order. */
static int __attribute__((noinline)) city_plan_repair(CityPlan *out,const CityPlan *old,
    const Stage *s,const JgsBatch *b,const float guard[6][4],float margin,unsigned mask)
{
    const JgsVert *v=stage_batch_vertices(s,b);const unsigned short *ix=stage_batch_indices(s,b);
    unsigned short codes[CITY_PLAN_VERTICES];memset(codes,0xff,b->n_vert*sizeof *codes);
    ClipMathPlanes local;const ClipMathPlanes *packed;RenderMathState math;
    packed=stage_draw_planes(guard,&local);render_math_begin(&math);clip_math_load(packed);
    out->count=out->indices=out->live=0;unsigned guarded=0,valid=0;
    for(unsigned r=0;r<old->count;r++)for(unsigned j=old->span[r].first;j<old->span[r].first+old->span[r].count;j+=3) {
        unsigned code=0;
        for(unsigned k=0;k<3;k++) {
            unsigned i=ix[j+k];
            if(codes[i]==0xffffu) {
                codes[i]=(unsigned short)clip_math_point_certificate(packed,&v[i].x,margin,mask);
                city_plan_fresh_codes[i]=(unsigned char)(codes[i]&63u);city_plan_work[3]++;
            }
            code|=codes[i];
        }
        unsigned live=code!=0,n=out->count;
        if(!live)guarded=CITY_PLAN_GUARDED;
        if(n && out->span[n-1].first+out->span[n-1].count==j && ((out->live>>(n-1))&1u)==live)
            out->span[n-1].count+=3;
        else {
            if(n==CITY_PLAN_SPANS)goto done;
            out->span[n].first=(unsigned short)j;out->span[n].count=3;out->count++;out->live|=live<<n;
        }
        out->indices+=3;
    }
    out->flags=CITY_PLAN_VALID|guarded|(old->flags&63u)|(mask<<16);valid=1;
done:
    render_math_end(&math);return valid;
}
static int city_plan_runs(const Stage *s,const JgsBatch *b,const float view[6][4],
                          unsigned mask,StageIndexRuns *runs)
{
    city_plan_fresh_batch=NULL;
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
    /* Repairs help when camera motion defeats most full recipes. Normal
       walking keeps the cheaper full-plan path. This uses existing work
       counters once per queried frame, without clocks or gameplay sampling. */
    if(repair_frame!=city_plan_frame) {
        unsigned queries=city_plan_work[0]-repair_queries,hits=city_plan_work[1]-repair_hits;
        repair_active=queries>=8 && hits*2u<queries;
        repair_frame=city_plan_frame;repair_queries=city_plan_work[0];repair_hits=city_plan_work[1];
    }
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
    unsigned screen_generation=entry ? entry->anchor-entry->screen_delta:0;
    const CityPlanView *screen_anchor=entry ? city_plan_views+(screen_generation&(CITY_PLAN_VIEWS-1)):NULL;
    int screen_anchored=screen_anchor && screen_generation && screen_anchor->generation==screen_generation;
    if(entry)entry->last=city_plan_frame;
    const float *extent=stage_batch_proof_extent(s,b);
    /* A screen-rejection-only plan has no retained inside decision. Its
       LIVE spans use the current guard, so guard motion cannot invalidate
       the saved screen omissions or require a new vertex pass. */
    int guard_valid=anchored && (entry->flags&CITY_PLAN_VALID) &&
        (!(entry->flags&CITY_PLAN_GUARDED) || (!(mask&~(entry->flags>>16)) &&
        stage_plane_proof(bound,anchor->guard,guard,mask,margin,-1,extent)));
    int screen_valid=screen_anchored && (entry->flags&CITY_PLAN_VALID) &&
        (guard_valid || (repair_active && city_partial_enabled)) &&
        stage_plane_proof(bound,screen_anchor->view,view,entry->flags&63u,margin,1,extent);
    unsigned degraded=screen_valid && !guard_valid && repair_active && city_partial_enabled;
    if(guard_valid && screen_valid) {
        city_plan_work[1]++;
    } else {
        /* A useful recipe should recover promptly after camera motion.
           Sixteen frames kept the full fallback loop running long after
           its guard certificate expired. Keep the existing vertex budget
           and failed-build throttle; only successful recipes retry sooner. */
        unsigned retry=entry && (entry->flags&CITY_PLAN_VALID) ? 4u:16u;
        if(entry && city_plan_frame-entry->stamp<retry){if(degraded)goto emit_plan;return 0;}
        /* A failed build is not a proof that a nearby view also fails.
           Keep exact-view failures, but retry changed views after at most
           60 frames so approaching a spot can converge without a mode reset. */
        if(anchored && !(entry->flags&CITY_PLAN_VALID) &&
           ((!memcmp(anchor->guard,guard,sizeof anchor->guard) && !memcmp(anchor->view,view,sizeof anchor->view)) ||
            (city_plan_frame-entry->stamp<60 && city_plan_planes_valid(bound,anchor->guard,guard,63,margin*8) &&
             city_plan_planes_valid(bound,anchor->view,view,63,margin*8))))return 0;
        if(b->n_vert>city_plan_budget){if(degraded)goto emit_plan;return 0;}
        for(unsigned p=0;p<6;p++)for(unsigned k=0;k<4;k++)
            if(!isfinite(guard[p][k]) || !isfinite(view[p][k]))return 0;
        if(!entry)entry=victim;
        CityPlan previous;if(degraded)previous=*entry;
        unsigned prior_generation=city_plan_view_generation;
        unsigned generation=city_plan_anchor(guard,view);
        /* Acquiring the new guard anchor may recycle the screen slot or
           wrap the generation counter. In either case build a fresh plan. */
        if(degraded && generation>=prior_generation && generation>=screen_generation &&
           generation-screen_generation<CITY_PLAN_VIEWS &&
           city_plan_views[screen_generation&(CITY_PLAN_VIEWS-1)].generation==screen_generation) {
            CityPlan repaired=previous;repaired.anchor=generation;
            repaired.screen_delta=(unsigned short)(generation-screen_generation);
            repaired.stamp=repaired.last=city_plan_frame;
            city_plan_budget-=b->n_vert;city_plan_work[2]++;
            if(city_plan_repair(&repaired,&previous,s,b,guard,margin,mask)) {
                *entry=repaired;city_plan_fresh_batch=b;degraded=0;
            } else {
                /* Keep the old omission proof and retry later. Every
                   retained span is checked against the live guard now. */
                entry->stamp=city_plan_frame;city_plan_work[5]++;
            }
            goto emit_plan;
        }
        entry->batch=b;entry->stamp=entry->last=city_plan_frame;entry->flags=0;entry->anchor=generation;entry->screen_delta=0;
        city_plan_budget-=b->n_vert;city_plan_work[2]++;
        if(!city_plan_build(entry,s,b,view,guard,margin,mask)){city_plan_work[5]++;return 0;}
        city_plan_fresh_batch=b;degraded=0;
    }
emit_plan:
    runs->count=entry->count;runs->indices=entry->indices;
    runs->live_spans=degraded ? (1u<<entry->count)-1u:entry->live;
    for(unsigned i=0;i<entry->count;i++)runs->span[i]=(StageIndexSpan){entry->span[i].first,entry->span[i].count};
    city_plan_work[4]+=entry->indices;return runs->live_spans ? 2:1;
}
