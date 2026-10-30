/* Reuse immutable city vertex half-space decisions across moving views.
   An entry keeps its original planes and marks vertices near each plane as
   uncertain. A batch-bound proof limits how far any plane equation can have
   moved at ANY vertex. Uncertain points always take the current-camera path.
   No clipped vertices or GPU-visible output are retained. Storage borrows
   the unused command-arena tail, not the heap. */
#define STAGE_POINT_CACHE_BYTES (48u*1024u)
#define STAGE_POINT_CACHE_SLOTS 64u
#define STAGE_RUN_LENGTH 0xffu
#define STAGE_RUN_INSIDE 0x4000u
#define STAGE_RUN_OUTSIDE 0x8000u
#define STAGE_RUN_SCREEN 0xc000u
#define STAGE_RUN_KIND 0xc000u
#ifdef JGR_TEST_CITY_RUNS
static int point_runs_enabled=1;
#else
#define point_runs_enabled 1
#endif
typedef struct {
    float planes[6][4];
    float view[4][4];
    const JgsBatch *batch;
    const JgsVert *vertices;
    unsigned short *codes;
    unsigned first,pages,last;
    float margin;
    unsigned view_valid,mask;
} StagePointEntry;
typedef struct {
    StagePointEntry *entry;int exact,view_checked,view_exact;
    unsigned run_first,run_end,run_kind;
} StagePointReuse;
static StagePointEntry *point_entries;
static unsigned short *point_payload;
static const Stage *point_owner;
static unsigned point_pages,point_cursor,point_serial;
static int point_cache_enabled=1;
static void point_cache_forget(void)
{point_entries=NULL;point_payload=NULL;point_owner=NULL;point_pages=point_cursor=point_serial=0;}
static void point_cache_clear(const Stage *s)
{stage_plan_clear(s);if(point_owner==s){memset(point_entries,0,STAGE_POINT_CACHE_SLOTS*sizeof *point_entries);point_cursor=0;}}
static void point_cache_bind(const Stage *s,void *memory,unsigned bytes)
{
    point_cache_forget();
    unsigned metadata=(STAGE_POINT_CACHE_SLOTS*sizeof(StagePointEntry)+63u)&~63u;
    if(bytes<metadata+16384)return;
    point_entries=memory;point_payload=(void *)((unsigned char *)memory+metadata);
    point_pages=(bytes-metadata)/64;point_owner=s;point_cache_clear(s);
}
static StagePointReuse point_cache_batch(const Stage *s,const JgsBatch *b,const JgsVert *vertices,
                                        const float view[6][4],const float guard[6][4],unsigned mask)
{
    StagePointReuse none={0};
    if(!point_cache_enabled || point_owner!=s || !s->batch_bounds || !b->n_vert ||
       stage_prepared.owner!=s || view!=stage_prepared.planes)return none;
    unsigned pages=(b->n_vert*2u+(b->n_idx/3u)*2u+63u)/64u;if(pages>point_pages/4)return none;
    const StageBatchBound *bound=s->batch_bounds+(b-s->batch);
    if(!isfinite(bound->cx) || !isfinite(bound->cy) || !isfinite(bound->cz) ||
       !isfinite(bound->r) || bound->r<0)return none;
    for(unsigned p=0;p<6;p++)for(unsigned k=0;k<4;k++)if(!isfinite(guard[p][k]))return none;
    unsigned set=((unsigned)(b-s->batch)*2654435761u)>>28;
    StagePointEntry *entry=NULL,*victim=point_entries+set*4;
    for(unsigned i=0;i<4;i++) {
        StagePointEntry *e=point_entries+set*4+i;
        if(e->batch==b && e->vertices==vertices){entry=e;break;}
        if(!e->batch || (victim->batch && e->last<victim->last))victim=e;
    }
    if(entry) {
        entry->last=++point_serial;
        if(!(mask&~entry->mask) && !memcmp(entry->planes,guard,sizeof entry->planes))return (StagePointReuse){entry,1};
        int valid=!(mask&~entry->mask);
        for(unsigned p=0;valid && p<6;p++)if(mask&(1u<<p)) {
            const float *a=entry->planes[p],*q=guard[p];
            float x=q[0]-a[0],y=q[1]-a[1],z=q[2]-a[2];
            float change=fabsf(x*bound->cx+y*bound->cy+z*bound->cz+(q[3]-a[3]))+
                bound->r*(fabsf(x)+fabsf(y)+fabsf(z));
            /* Covers equation/subtraction/GE rounding, including large
               world coordinates. Half the stored margin is still reserved. */
            float error=.25f+2e-4f*(fabsf(bound->cx)+fabsf(bound->cy)+fabsf(bound->cz)+
                3.f*bound->r+fabsf(q[3])+fabsf(a[3]));
            if(!(change+error<entry->margin*.5f)){valid=0;break;}
        }
        if(valid)return (StagePointReuse){entry,0};
    } else {
        entry=victim;
        unsigned first=point_cursor;if(first+pages>point_pages)first=0;
        for(unsigned i=0;i<STAGE_POINT_CACHE_SLOTS;i++) {
            StagePointEntry *e=point_entries+i;
            if(e->batch && first<e->first+e->pages && e->first<first+pages)e->batch=NULL;
        }
        entry->codes=point_payload+first*32;entry->first=first;entry->pages=pages;
        entry->view_valid=0;
        memset(entry->codes,0,pages*64);
        point_cursor=first+pages;
    }
    entry->batch=b;entry->vertices=vertices;entry->last=++point_serial;
    entry->margin=32.f+.05f*bound->r;entry->mask=mask;
    memcpy(entry->planes,guard,sizeof entry->planes);
    /* The view anchor is independent. Retain its screen certificates when
       refreshing guard codes, just as the point-only cache did. */
    memset(entry->codes,0,b->n_vert*2u);
    unsigned short *runs=entry->codes+b->n_vert;
    for(unsigned i=0;i<b->n_idx/3u;i++)
        if((runs[i]&STAGE_RUN_KIND)!=STAGE_RUN_SCREEN)runs[i]=0;
    return (StagePointReuse){entry,1};
}
static unsigned short *point_cache_rejects(StagePointReuse *reuse,const float view[6][4])
{
    StagePointEntry *e=reuse->entry;if(!e)return NULL;
    unsigned short *rejects=e->codes+e->batch->n_vert;
    if(reuse->view_checked)return rejects;
    reuse->view_checked=1;
    if(e->view_valid) {
        if(!memcmp(e->view,view,sizeof e->view)){reuse->view_exact=1;return rejects;}
        const StageBatchBound *bound=point_owner->batch_bounds+(e->batch-point_owner->batch);
        int valid=1;
        for(unsigned p=0;p<4;p++) {
            const float *a=e->view[p],*q=view[p];
            float x=q[0]-a[0],y=q[1]-a[1],z=q[2]-a[2];
            float change=fabsf(x*bound->cx+y*bound->cy+z*bound->cz+(q[3]-a[3]))+
                bound->r*(fabsf(x)+fabsf(y)+fabsf(z));
            float error=.25f+2e-4f*(fabsf(bound->cx)+fabsf(bound->cy)+fabsf(bound->cz)+
                3.f*bound->r+fabsf(q[3])+fabsf(a[3]));
            if(!(change+error<e->margin*.5f)){valid=0;break;}
        }
        if(valid)return rejects;
    }
    /* The triangle certificate has a separate camera anchor: rotating the
       view may invalidate it before the much wider GE guard needs refresh. */
    memcpy(e->view,view,sizeof e->view);e->view_valid=1;reuse->view_exact=1;
    /* The two anchors have different lifetimes. A view-plane refresh must
       not discard runs still certified by the wider guard planes. */
    for(unsigned i=0;i<e->batch->n_idx/3u;i++)
        if((rejects[i]&STAGE_RUN_KIND)==STAGE_RUN_SCREEN)rejects[i]=0;
    reuse->run_kind=0;return rejects;
}
static inline int point_cache_code(StagePointReuse reuse,unsigned index,unsigned mask,unsigned *code)
{
    if(!reuse.entry)return 0;
    unsigned saved=reuse.entry->codes[index];
    if(!(saved&4096u) || (!reuse.exact && ((saved>>6)&mask)))return 0;
    *code=saved&mask;return 1;
}
/* A run stores only a decision and a source-index length, never a GU pointer
   or interpolated vertex. Its first triangle skips the entire span. Keep a
   one-triangle certificate at each later start as well: current group cuts
   may enter the middle of a previously recorded run. */
static void point_cache_record(StagePointReuse *reuse,unsigned triangle,unsigned kind)
{
    StagePointEntry *e=reuse->entry;if(!e)return;
    unsigned short *runs=e->codes+e->batch->n_vert;
    runs[triangle]=(unsigned short)(kind|1u);
    if(point_runs_enabled && reuse->run_kind==kind && reuse->run_end==triangle &&
       triangle-reuse->run_first<STAGE_RUN_LENGTH)
        runs[reuse->run_first]=(unsigned short)(kind|(triangle-reuse->run_first+1u));
    else {reuse->run_first=triangle;reuse->run_kind=kind;}
    reuse->run_end=triangle+1;
}
static void point_cache_record_guard(StagePointReuse *reuse,unsigned triangle,unsigned mask,unsigned certificate)
{
    StagePointEntry *e=reuse->entry;if(!point_runs_enabled || !e)return;
    /* Packed by the existing classification prepass: any outcode, any
       uncertainty, then shared outcode. Missing entries are all uncertain. */
    unsigned all=certificate&63u,uncertain=(certificate>>6)&mask;
    /* Remember which planes an inside certificate covers. Current group
       bounds certify omitted planes, and a later broader mask falls back.
       A shared outside plane alone suffices to certify rejection. */
    if(!(all&mask) && !uncertain)point_cache_record(reuse,triangle,STAGE_RUN_INSIDE|(mask<<8));
    else {
        unsigned shared=((certificate>>12)&mask)&~uncertain;
        if(shared)point_cache_record(reuse,triangle,STAGE_RUN_OUTSIDE|(shared<<8));
    }
}
static unsigned point_cache_run(StagePointReuse *reuse,unsigned triangle,unsigned limit,unsigned mask,
                                const float view[6][4])
{
    StagePointEntry *e=reuse->entry;if(!point_runs_enabled || !e)return 0;
    unsigned run=e->codes[e->batch->n_vert+triangle];
    if((run&STAGE_RUN_KIND)==STAGE_RUN_INSIDE && (mask&~(run>>8)&63u))return 0;
    /* point_cache_batch revalidates only the current batch mask. Require a
       shared outside plane that was revalidated for this group as well. */
    if((run&STAGE_RUN_KIND)==STAGE_RUN_OUTSIDE && !(mask&(run>>8)&63u))return 0;
    if((run&STAGE_RUN_KIND)==STAGE_RUN_SCREEN) {
        if(!clip_reject_enabled)return 0;
        /* Revalidate the actual screen planes once per batch, before the
           first screen-run hit; guard-only runs need no view-plane work. */
        run=point_cache_rejects(reuse,view)[triangle];
    }
    unsigned count=run&STAGE_RUN_LENGTH;
    if(count>limit)count=limit;
    if(!count)return 0;
    return (run&STAGE_RUN_KIND)|count;
}
