#ifndef JGR_COLLISION_GANG_FLOOR_H
#define JGR_COLLISION_GANG_FLOOR_H
/* Nearby feet often share only a few of the triangles in a 128-unit city
   cell. Keep their logical IDs in source order, including their original
   patch registration. All current-ray predicates still use the real inputs. */
enum {COL_FOOT_REGIONS=8,COL_FOOT_CANDIDATES=32};
typedef struct {int id;const ColEntry *entry;} ColFootCandidate;
typedef struct {
    const Collision *world;
    unsigned mask,count;
    float low[3],high[3];
    ColFootCandidate candidates[COL_FOOT_CANDIDATES];
} ColFootRegion;
static ColFootRegion foot_regions[COL_FOOT_REGIONS];
static unsigned foot_next;
static void foot_regions_forget(const Collision *world)
{
    for(unsigned i=0;i<COL_FOOT_REGIONS;i++)if(foot_regions[i].world==world)foot_regions[i].world=NULL;
}
static int triangle_outside_ray_box(const ColTri *t,const float low[3],const float high[3])
{
    for(unsigned k=0;k<3;k++)
        if((t->v[k]<low[k] && t->v[k+3]<low[k] && t->v[k+6]<low[k]) ||
           (t->v[k]>high[k] && t->v[k+3]>high[k] && t->v[k+6]>high[k]))return 1;
    return 0;
}
static ColFootRegion *foot_region(const Collision *world,unsigned mask,const float low[3],
                                  const float high[3],ColWalk *walk)
{
    if(!world->source || world_grid_active(world))return NULL;
    for(unsigned i=0;i<COL_FOOT_REGIONS;i++){
        ColFootRegion *r=foot_regions+i;
        if(r->world==world && r->mask==mask &&
           low[0]>=r->low[0] && high[0]<=r->high[0] &&
           low[2]>=r->low[2] && high[2]<=r->high[2] &&
           low[1]>=r->low[1] && high[1]<=r->high[1])
            return r->count<=COL_FOOT_CANDIDATES ? r:NULL;
    }
    float lo[3],hi[3];
    for(unsigned k=0;k<3;k++){
        if(fabsf(low[k])>1048576.f || fabsf(high[k])>1048576.f ||
           high[k]-low[k]>(k==1 ? 4096.f:24.f))return NULL;
        /* Bounds are outward-rounded integral coordinates from the ray. */
        lo[k]=floorf(low[k]*(1.f/16.f))*16.f;
        hi[k]=floorf(high[k]*(1.f/16.f))*16.f+15.f;
    }
    int cell[2]={0},supplemental=world->cellstart && world->cellidx && world->gw>0 && world->gh>0 && world->cell>0.f;
    for(unsigned k=0;k<2;k++){
        unsigned axis=k*2;
        /* Every narrower query must visit exactly the same ordered source
           and supplemental cells, including when their origins differ. */
        if(floorf(lo[axis]*(1.f/128.f))!=floorf(hi[axis]*(1.f/128.f)))return NULL;
        if(supplemental){
            float origin=k ? world->z0:world->x0;int count=k ? world->gh:world->gw;
            cell[k]=collision_grid_cell(lo[axis],origin,world->cell,count);
            int last=collision_grid_cell(hi[axis],origin,world->cell,count);
            if(cell[k]!=last){
                /* Supplemental bins can start at a fractional world position.
                   Trim just the end whose spare padding crossed a cell edge. */
                int first=collision_grid_cell(low[axis],origin,world->cell,count);
                if(first!=collision_grid_cell(high[axis],origin,world->cell,count))return NULL;
                if(cell[k]!=first)lo[axis]=low[axis];
                if(last!=first)hi[axis]=high[axis];
                cell[k]=first;
            }
        }
    }
    int grid=supplemental && cell[0]>=0 && cell[0]<world->gw && cell[1]>=0 && cell[1]<world->gh;
    ColFootRegion *r=foot_regions+(foot_next++%COL_FOOT_REGIONS);
    r->world=world;r->mask=mask;r->count=0;
    memcpy(r->low,lo,sizeof lo);memcpy(r->high,hi,sizeof hi);
    /* Enumerate a superset. The synthetic endpoints perform an ordinary
       box-overlap test and the infinite sphere admits every patch. */
    float sphere[4]={0,0,0,INFINITY};
    source_walk_begin(walk,world,lo,hi,sphere,lo,hi,mask ? mask:65535,
                      grid ? cell[0]:0,grid ? cell[0]:-1,grid ? cell[1]:0,grid ? cell[1]:-1);
    walk->subpatches=world->source->subpatches;walk->sub_low=lo;walk->sub_high=hi;
    int id;
    while((id=source_walk_next(walk))>=0){
        const ColTri *t=static_triangle(world,id);
        if((mask && !(mask&t->mask)) || triangle_outside_ray_box(t,lo,hi))continue;
        if(r->count==COL_FOOT_CANDIDATES){r->count++;return NULL;}
        ColFootCandidate *candidate=r->candidates+r->count++;
        candidate->id=id;
        candidate->entry=walk->original ? walk->batch[walk->lane-1]:NULL;
    }
    return r;
}
static int foot_source_visible(const ColSource *source,const ColEntry *e,const SourceProbe *query,
                               const float low[3],const float high[3])
{
    if(e->ymin>high[1] || e->ymax<low[1])return 0;
    const ColPatch *patch=source->patches+e->patch;
    for(unsigned k=0;k<3;k++)
        if(query->center[k]<patch->low[k]-query->radius || query->center[k]>patch->high[k]+query->radius)return 0;
    return source_segment_box(patch,query->start,query->end);
}
#endif
