/* No draw-time hook, heap allocation, or file reads. The JVO loader has
   already verified the complete original resident geometry. Offline checks
   certify isolated sign fronts, their backing, immutable near/far aliases,
   and conservative visibility-group bounds. Grow existing object, batch,
   clip spheres and box extents where necessary without moving their centers.
   Track strips also translate their inset occluders. Every surface retains
   its original material and draw path. */
#include "stage_sign_offsets.h"
typedef struct {
    unsigned short object,batch,index,vertex,alias,flags;
    float distance; /* zero uses the set's default; detached signs may need more */
} StageSignOffset;
typedef struct {
    unsigned key,count;
    const StageSignOffset *records;
    unsigned track_strips; /* complete horizontal quads at the end of this set */
} StageSignSet;
#include "stage_sign_offset_data.inc"
#include "stage_shadow_offset_data.inc"
#include "stage_detached_offset_data.inc"
static const Stage *sign_offset_owner;
static const unsigned char *sign_offset_base;
static const StageSignSet *sign_offset_set;
static const Stage *shadow_offset_owner;
static const unsigned char *shadow_offset_base;
static const StageSignSet *shadow_offset_set;
static const Stage *detached_offset_owner;
static const unsigned char *detached_offset_base;
static int detached_offset_count;

/* These prepared Grind banks change distant geometry while retaining all of
   the calibrated sign fronts, backing and aliases in stage6_sign_offsets. */
#define GRIND_SIGN_SET(key) {key,sizeof stage6_sign_offsets / sizeof *stage6_sign_offsets,stage6_sign_offsets}
static const StageSignSet grind_sign_variants[]={
    GRIND_SIGN_SET(0x0fea543eu), GRIND_SIGN_SET(0x9bc6fc33u),
    GRIND_SIGN_SET(0x9f2e9920u), GRIND_SIGN_SET(0x56a8465eu), GRIND_SIGN_SET(0x8e236946u),
    GRIND_SIGN_SET(0x615738f4u), GRIND_SIGN_SET(0xdb07eb9cu), GRIND_SIGN_SET(0x28aa01c6u),
    GRIND_SIGN_SET(0x47ec880bu), GRIND_SIGN_SET(0xdffe5da8u), GRIND_SIGN_SET(0xff4119feu), GRIND_SIGN_SET(0xa761fbbbu),
};
#undef GRIND_SIGN_SET

static const StageSignSet *stage_sign_set(unsigned key)
{
    for(unsigned i=0;i<sizeof stage_sign_sets/sizeof *stage_sign_sets;i++)
        if(stage_sign_sets[i].key==key)return stage_sign_sets+i;
    for(unsigned i=0;i<sizeof grind_sign_variants/sizeof *grind_sign_variants;i++)
        if(grind_sign_variants[i].key==key)return grind_sign_variants+i;
    return NULL;
}

static void stage_sign_offsets_forget(const Stage *s)
{
    if(sign_offset_owner==s){sign_offset_owner=NULL;sign_offset_base=NULL;sign_offset_set=NULL;}
    if(shadow_offset_owner==s){shadow_offset_owner=NULL;shadow_offset_base=NULL;shadow_offset_set=NULL;}
    if(detached_offset_owner==s){detached_offset_owner=NULL;detached_offset_base=NULL;detached_offset_count=0;}
}

static int stage_sign_normal(const Stage *s,const StageSignOffset *r,float n[3])
{
    const JgsBatch *b=s->batch+r->batch;
    const JgsVert *v=stage_batch_vertices(s,b);
    const unsigned short *ix=stage_batch_indices(s,b)+r->index;
    for(unsigned i=0;i<6;i++)if(ix[i]<r->vertex || ix[i]-r->vertex>=4u)return 0;
    float a[3]={v[ix[1]].x-v[ix[0]].x,v[ix[1]].y-v[ix[0]].y,v[ix[1]].z-v[ix[0]].z};
    float c[3]={v[ix[2]].x-v[ix[0]].x,v[ix[2]].y-v[ix[0]].y,v[ix[2]].z-v[ix[0]].z};
    n[0]=a[1]*c[2]-a[2]*c[1];n[1]=a[2]*c[0]-a[0]*c[2];n[2]=a[0]*c[1]-a[1]*c[0];
    float length=sqrtf(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
    if(!isfinite(length) || length<1e-5f)return 0;
    for(unsigned k=0;k<3;k++)n[k]/=length;
    return 1;
}

static void stage_sign_grow_sphere(float *radius,float cx,float cy,float cz,const JgsVert v[4])
{
    for(unsigned j=0;j<4;j++) {
        float x=v[j].x-cx,y=v[j].y-cy,z=v[j].z-cz;
        float distance=x*x+y*y+z*z;
        if(distance>(*radius)*(*radius))*radius=sqrtf(distance)+.002f;
    }
}

static void stage_sign_grow_clip(Stage *s,const StageSignOffset *r,const JgsVert v[4])
{
    if(!s->clip_groups || !s->group_bounds || s->clip_groups[r->batch]==~0u)return;
    const JgsBatch *b=s->batch+r->batch;
    unsigned directory=s->clip_groups[r->batch],first=directory&~STAGE_CLIP_REFINED;
    unsigned reference=reference_group_count(s,b);
    for(unsigned level=0;level<2;level++) {
        if(level ? !(directory&STAGE_CLIP_REFINED):!reference)continue;
        unsigned step=level ? 96:STAGE_CLIP_GROUP_INDICES;
        unsigned base=first+(level ? reference:0);
        for(unsigned g=r->index/step;g<=(r->index+5u)/step;g++) {
            StageBatchBound *bound=s->group_bounds+base+g;
            stage_sign_grow_sphere(&bound->r,bound->cx,bound->cy,bound->cz,v);
            /* Offsets are load-time render edits. Invalidate the optional
               tight box and use the expanded sphere for these few groups. */
            if(s->group_boxes)s->group_boxes[base+g]=~0u;
        }
    }
}

/* A JVO can be regenerated against identical city geometry. Find the
   actual inset surface by owner and plane before moving a track strip.
   If the sidecar differs, the independent sign corrections still apply. */
static StageOccluder *stage_track_occluder(const Stage *s,const StageSignOffset *r)
{
    StageVisibilityHeader *h=(void *)visibility_arena;
    StageOccluder *occluders=(void *)((StageBox *)(h+1)+h->objects),*result=NULL;
    const JgsVert *v=stage_batch_vertices(s,s->batch+r->batch)+r->vertex;
    float xmin=v[0].x,xmax=xmin,zmin=v[0].z,zmax=zmin;
    for(unsigned j=1;j<4;j++){
        xmin=fminf(xmin,v[j].x);xmax=fmaxf(xmax,v[j].x);
        zmin=fminf(zmin,v[j].z);zmax=fmaxf(zmax,v[j].z);
    }
    for(unsigned i=0;i<h->occluders;i++){
        StageOccluder *o=occluders+i;
        if((o->count>>3)==r->object+1u)return NULL;
        if(o->owner!=r->object)continue;
        if(result || o->count!=4 || fabsf(o->center[1]-v[0].y)>.001f)return NULL;
        for(unsigned j=0;j<4;j++){
            const float *p=o->point[j];
            if(fabsf(p[1]-v[0].y)>.001f || p[0]<xmin || p[0]>xmax || p[2]<zmin || p[2]>zmax)return NULL;
        }
        result=o;
    }
    return result;
}

static int stage_apply_surface_offsets(Stage *s,const StageSignSet *set,float offset)
{
    unsigned count=set->count;
    StageOccluder *tracks[3];
    if(set->track_strips>3 || set->track_strips>count)return -1;
    unsigned first_track=count-set->track_strips;
    const StageSignOffset *records=set->records;
    /* Validate the entire selection before writing any vertex. Aliases use
       the same authored vertex range, but may have separate paged storage. */
    for(unsigned i=0;i<count;i++) {
        const StageSignOffset *r=records+i;
        if(!isfinite(r->distance) || r->distance<0.f || r->distance>2.25f)return -1;
        if(r->object>=s->h->n_obj || r->batch>=s->h->n_batch)return -1;
        const JgsObj *o=s->obj+r->object;const JgsBatch *b=s->batch+r->batch;
        /* Exact flags are certified with each bank; no material is changed. */
        if((o->flags&~JGS_O_FAR) || b->flags!=r->flags || r->batch<o->first_batch ||
           r->batch-o->first_batch>=o->n_batch || r->index+6u>b->n_idx ||
           r->vertex+4u>b->n_vert || r->alias>i)return -1;
        if(r->alias) {
            const StageSignOffset *a=records+r->alias-1;
            const JgsBatch *ab=s->batch+a->batch;
            if(ab->vert_off+a->vertex!=b->vert_off+r->vertex || a->distance!=r->distance)return -1;
        }
        float normal[3];if(!stage_sign_normal(s,r,normal))return -1;
    }
    for(unsigned i=first_track;i<count;i++){
        tracks[i-first_track]=stage_track_occluder(s,records+i);
        if(!tracks[i-first_track]){count=first_track;break;}
    }
    gfx_wait_idle();
    stage_frustum_forget();
    point_cache_clear(s);
    StageBox *boxes=(void *)(visibility_arena+sizeof(StageVisibilityHeader));
    for(unsigned i=0;i<count;i++) {
        const StageSignOffset *r=records+i;const JgsBatch *b=s->batch+r->batch;
        JgsVert *v=(JgsVert *)stage_batch_vertices(s,b)+r->vertex;
        int shared=0;
        if(r->alias) {
            const StageSignOffset *a=records+r->alias-1;
            shared=v==stage_batch_vertices(s,s->batch+a->batch)+a->vertex;
        }
        if(!shared) {
            float n[3];stage_sign_normal(s,r,n);
            float distance=r->distance>0.f ? r->distance:offset;
            for(unsigned j=0;j<4u;j++) {
                v[j].x+=distance*n[0];
                v[j].y+=distance*n[1];
                v[j].z+=distance*n[2];
            }
            if(i>=first_track) {
                StageOccluder *o=tracks[i-first_track];
                for(unsigned j=0;j<4;j++)o->point[j][1]+=distance;
                o->center[1]+=distance;
            }
        }
        /* Bounds are existing allocations. Only affected radii/extents can
           grow; centers and visibility-group/grid data are fixed.
           Shared near/far storage still gets each descriptor's bounds. */
        JgsObj *o=s->obj+r->object;
        stage_sign_grow_sphere(&o->r,o->cx,o->cy,o->cz,v);
        if(s->batch_bounds) {
            StageBatchBound *bound=s->batch_bounds+r->batch;
            stage_sign_grow_sphere(&bound->r,bound->cx,bound->cy,bound->cz,v);
        }
        stage_sign_grow_clip(s,r,v);
        for(unsigned j=0;j<4u;j++) {
            float p[3]={v[j].x,v[j].y,v[j].z};
            for(unsigned k=0;k<3;k++) {
                float d=fabsf(p[k]-boxes[r->object].center[k]);
                if(d>boxes[r->object].extent[k])boxes[r->object].extent[k]=d+.002f;
                if(s->batch_bounds && visibility_batch_extents && r->batch<visibility_batch_count) {
                    d=fabsf(p[k]-(&s->batch_bounds[r->batch].cx)[k]);
                    if(d>visibility_batch_extents[r->batch][k])
                        visibility_batch_extents[r->batch][k]=d+.002f;
                }
            }
        }
    }
    sceKernelDcacheWritebackAll();stage_prepared_forget();visibility_selection.valid=0;
    return (int)count;
}

int stage_apply_sign_offsets(Stage *s)
{
    if(!s || !s->base)return 0;
    if(sign_offset_owner==s && sign_offset_base==s->base)return (int)sign_offset_set->count;
    if(visibility_owner!=s->base)return 0;
    const StageSignSet *set=stage_sign_set(((const StageVisibilityHeader *)visibility_arena)->key);
    if(!set)return 0;
    int count=stage_apply_surface_offsets(s,set,STAGE_SIGN_OFFSET);
    if(count>=0){sign_offset_owner=s;sign_offset_base=s->base;sign_offset_set=set;}
    return count;
}

int stage_apply_shadow_offsets(Stage *s)
{
    if(!s || !s->base)return 0;
    if(shadow_offset_owner==s && shadow_offset_base==s->base)return (int)shadow_offset_set->count;
    if(visibility_owner!=s->base)return 0;
    unsigned key=((const StageVisibilityHeader *)visibility_arena)->key;
    for(unsigned i=0;i<sizeof stage_shadow_sets/sizeof *stage_shadow_sets;i++) {
        const StageSignSet *set=stage_shadow_sets+i;
        if(set->key!=key)continue;
        int count=stage_apply_surface_offsets(s,set,STAGE_SHADOW_OFFSET);
        if(count>=0){shadow_offset_owner=s;shadow_offset_base=s->base;shadow_offset_set=set;}
        return count;
    }
    return 0;
}

int stage_apply_detached_offsets(Stage *s)
{
    if(!s || !s->base)return 0;
    if(detached_offset_owner==s && detached_offset_base==s->base)return detached_offset_count;
    if(visibility_owner!=s->base)return 0;
    unsigned key=((const StageVisibilityHeader *)visibility_arena)->key;
    for(unsigned i=0;i<sizeof stage_detached_sets/sizeof *stage_detached_sets;i++) {
        const StageSignSet *set=stage_detached_sets+i;
        if(set->key!=key)continue;
        int count=stage_apply_surface_offsets(s,set,STAGE_DETACHED_OFFSET);
        if(count>=0){detached_offset_owner=s;detached_offset_base=s->base;detached_offset_count=count;}
        return count;
    }
    return 0;
}
