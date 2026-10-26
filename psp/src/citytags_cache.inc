/* Owned with CityTags, never borrowed by GE. Capacity includes every source
   triangle, so reveal updates cannot allocate or overflow. A failed/oversize
   cache uses the existing visibility scan; geometry and draw order agree. */
#define WALL_CACHE_LIMIT (32u*1024u)
typedef struct {unsigned stroke,reveal,mode,first,runs;} WallCacheMesh;
typedef struct {
    unsigned short first,triangles,index,kept;
    unsigned texture,flags;
} WallCacheRun;
typedef struct {unsigned meshes,runs,triangles,bytes;} WallCache;
static WallCacheMesh *wall_cache_meshes(WallCache *c){return (void *)(c+1);}
static WallCacheRun *wall_cache_runs(WallCache *c){return (void *)(wall_cache_meshes(c)+c->meshes);}
static unsigned short *wall_cache_indices(WallCache *c){return (void *)(wall_cache_runs(c)+c->runs);}
#ifndef WALL_CACHE_ALLOC
#define WALL_CACHE_ALLOC malloc
#endif
static WallCache *wall_cache_create(const CityTags *tags)
{
    unsigned triangles=0,runs=0;
    for(unsigned i=0;i<tags->count;i++) {
        const GfoTemplate *t=tags->mesh[i];const GfoVertex *v=gfo_vertices(t);
        const unsigned *material=(const void *)(v+t->nvertex);
        triangles+=t->nvertex/3;
        if(triangles>65535u)goto unavailable;
        for(unsigned first=0;first<t->nvertex/3;) {
            unsigned end=first+1;while(end<t->nvertex/3 && !memcmp(material+first*3,material+end*3,12))end++;
            runs++;first=end;
        }
    }
    unsigned bytes=sizeof(WallCache)+tags->count*sizeof(WallCacheMesh)+runs*sizeof(WallCacheRun)+triangles*2u;
    if(bytes>WALL_CACHE_LIMIT)goto unavailable;
    WallCache *c=WALL_CACHE_ALLOC(bytes);if(!c)goto unavailable;
    *c=(WallCache){tags->count,runs,triangles,bytes};
    WallCacheMesh *meshes=wall_cache_meshes(c);WallCacheRun *plan=wall_cache_runs(c);
    unsigned at=0,index=0;
    for(unsigned i=0;i<tags->count;i++) {
        const GfoTemplate *t=tags->mesh[i];const GfoVertex *v=gfo_vertices(t);
        const unsigned *material=(const void *)(v+t->nvertex);
        meshes[i]=(WallCacheMesh){.mode=2,.first=at}; /* neither mode 0 nor 1: invalid */
        for(unsigned layer=0;layer<2;layer++)for(unsigned first=0;first<t->nvertex/3;) {
            unsigned end=first+1;while(end<t->nvertex/3 && !memcmp(material+first*3,material+end*3,12))end++;
            unsigned tex=material[first*3];
            if(tex==1-layer) {
                plan[at++]=(WallCacheRun){first*3,end-first,index,0,tex,material[first*3+1]};
                index+=end-first;
            }
            first=end;
        }
        meshes[i].runs=at-meshes[i].first;
    }
    wall_cache_totals[0]++;
    if(bytes>wall_cache_totals[6])wall_cache_totals[6]=bytes;
    return c;
unavailable:
    wall_cache_totals[7]++;return NULL;
}
static WallCacheMesh *wall_cache_update(WallCache *cache,unsigned owner,const GfoTemplate *t,
                                       const GfoProgress *p,unsigned mode)
{
    WallCacheMesh *mesh=wall_cache_meshes(cache)+owner;
    if(mesh->mode==mode && mesh->stroke==p->stroke && mesh->reveal==p->reveal) {
        wall_cache_totals[1]++;return mesh;
    }
    const GfoVertex *src=gfo_vertices(t);
    WallCacheRun *runs=wall_cache_runs(cache)+mesh->first;
    unsigned short *indices=wall_cache_indices(cache);
    for(unsigned r=0;r<mesh->runs;r++) {
        WallCacheRun *run=runs+r;unsigned kept=0;
        int discard=graffiti_zero_alpha_discard(run->flags);
        for(unsigned j=run->first;j<run->first+run->triangles*3u;j+=3)
            if(!discard || graffiti_triangle_visible(p,src+j,mode))indices[run->index+kept++]=(unsigned short)j;
        run->kept=kept;
    }
    mesh->mode=mode;mesh->stroke=p->stroke;mesh->reveal=p->reveal;
    wall_cache_totals[2]++;return mesh;
}
