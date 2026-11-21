#include "shadow_wall_sections.h"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double x,y; } Point;
typedef struct { float x,y; } RayPoint;
typedef struct { double x,y,z; } Vec;
typedef struct { Vec low,high; } Box;
typedef struct { unsigned count; Point p[]; } Polygon;
typedef struct { Polygon **p; unsigned count,capacity; } Cells;
typedef struct { Vec origin,u,v,normal; Box bounds; } Plane;
typedef struct {
    const uint16_t *indices;
    Vec *vertices;
    RayPoint *ray_points;
    Box bounds;
    unsigned ni,placement;
} Caster;
typedef struct {
    ShadowWallSections out;
    unsigned cell_capacity,vertex_capacity,term_capacity;
} Builder;

/* World-space arithmetic is only used at load. The final fan vertices are
   floats, like the source JGS geometry. */
static const double epsilon=1e-8;
static Vec add(Vec a,Vec b){return (Vec){a.x+b.x,a.y+b.y,a.z+b.z};}
static Vec sub(Vec a,Vec b){return (Vec){a.x-b.x,a.y-b.y,a.z-b.z};}
static Vec scale(Vec v,double s){return (Vec){v.x*s,v.y*s,v.z*s};}
static double dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static Vec cross(Vec a,Vec b){return (Vec){a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
static Vec transform(const float *m,Vec v)
{
    return (Vec){m[0]*v.x+m[1]*v.y+m[2]*v.z+m[3],m[4]*v.x+m[5]*v.y+m[6]*v.z+m[7],
                 m[8]*v.x+m[9]*v.y+m[10]*v.z+m[11]};
}
static void extend(Box *b,Vec p)
{
    b->low.x=fmin(b->low.x,p.x);b->high.x=fmax(b->high.x,p.x);
    b->low.y=fmin(b->low.y,p.y);b->high.y=fmax(b->high.y,p.y);
    b->low.z=fmin(b->low.z,p.z);b->high.z=fmax(b->high.z,p.z);
}
static int overlaps(Box a,Box b)
{
    return a.low.x<=b.high.x+epsilon && b.low.x<=a.high.x+epsilon &&
           a.low.y<=b.high.y+epsilon && b.low.y<=a.high.y+epsilon &&
           a.low.z<=b.high.z+epsilon && b.low.z<=a.high.z+epsilon;
}
static int grow(void **p,unsigned *capacity,unsigned needed,size_t stride)
{
    if(needed<=*capacity)return 1;
    unsigned size=*capacity;
    if(size<8)size=8;
    while(size<needed){if(size>UINT_MAX/2)return 0;size*=2;}
    if(size>SIZE_MAX/stride)return 0;
    void *next=realloc(*p,size*stride);if(!next)return 0;
    *p=next;*capacity=size;return 1;
}
/* Keep only resident section data. A failed optional shrink keeps the
   already-valid block, just as it was returned by grow(). */
static void trim(void **p,unsigned used,unsigned capacity,size_t stride)
{
    if(used && used<capacity){
        void *smaller=realloc(*p,used*stride);
        if(smaller)*p=smaller;
    }
}
static Polygon *polygon(unsigned n)
{
    if((uint64_t)n*sizeof(Point)+sizeof(Polygon)>SIZE_MAX)return NULL;
    Polygon *p=malloc(sizeof *p+n*sizeof(Point));if(p)p->count=0;return p;
}
static void close_cells(Cells *c)
{
    for(unsigned i=0;i<c->count;i++)free(c->p[i]);
    free(c->p);
}
static double line(Point a,Point b,Point p)
{return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x);}
static Point interpolate(Point a,Point b,double t)
{return (Point){a.x+t*(b.x-a.x),a.y+t*(b.y-a.y)};}
static double area2(const Polygon *p)
{
    double area=0;
    for(unsigned i=1;i+1<p->count;i++)area+=line(p->p[0],p->p[i],p->p[i+1]);
    return area;
}
/* The cut must meet the polygon along the actual finite section segment.
   Extending every edge of every distant section into an infinite line
   produces unnecessary pieces and crossings on unrelated parts of a wall. */
static int touches(const Polygon *p,Point a,Point b)
{
    double start=0,end=1;
    for(unsigned i=0,j=p->count-1;i<p->count;j=i++){
        Point x=p->p[j],y=p->p[i];
        double s=line(x,y,a),t=line(x,y,b);
        if(s< -epsilon && t< -epsilon)return 0;
        if(s< -epsilon)start=fmax(start,s/(s-t));
        else if(t< -epsilon)end=fmin(end,s/(s-t));
        if(end<start+1e-12)return 0;
    }
    return 1;
}
static int split(Cells *cells,Point a,Point b)
{
    double len=hypot(b.x-a.x,b.y-a.y);
    if(len<epsilon)return 1;
    unsigned original=cells->count;
    for(unsigned k=0;k<original;k++){
        Polygon *old=cells->p[k];
        if(!touches(old,a,b))continue;
        double lo=DBL_MAX,hi=-DBL_MAX;
        for(unsigned i=0;i<old->count;i++){
            double d=line(a,b,old->p[i])/len;lo=fmin(lo,d);hi=fmax(hi,d);
        }
        if(lo>=-epsilon || hi<=epsilon)continue;
        Polygon *left=polygon(old->count+2),*right=polygon(old->count+2);
        if(!left || !right){free(left);free(right);return 0;}
        for(unsigned i=0,j=old->count-1;i<old->count;j=i++){
            Point p=old->p[j],q=old->p[i];
            double s=line(a,b,p)/len,t=line(a,b,q)/len;
            if(fabs(s)<=epsilon)s=0;
            if(fabs(t)<=epsilon)t=0;
            if((s<0 && t>0)||(s>0 && t<0)){
                Point cut=interpolate(p,q,s/(s-t));
                left->p[left->count++]=cut;right->p[right->count++]=cut;
            }
            if(t>=0)left->p[left->count++]=q;
            if(t<=0)right->p[right->count++]=q;
        }
        if(area2(left)<1e-12 || area2(right)<1e-12){free(left);free(right);continue;}
        if(!grow((void **)&cells->p,&cells->capacity,cells->count+1,sizeof *cells->p)){
            free(left);free(right);return 0;
        }
        free(old);cells->p[k]=left;cells->p[cells->count++]=right;
    }
    return 1;
}
static Point project(const Plane *wall,Vec p)
{Vec d=sub(p,wall->origin);return (Point){dot(d,wall->u),dot(d,wall->v)};}
static Vec unproject(const Plane *wall,Point p)
{return add(wall->origin,add(scale(wall->u,p.x),scale(wall->v,p.y)));}
static int cut_triangle(Cells *cells,const Plane *wall,const Vec t[3],const double dist[3])
{
    Box bounds={t[0],t[0]};extend(&bounds,t[1]);extend(&bounds,t[2]);
    if(!overlaps(bounds,wall->bounds))return 1;
    if(dist[0]==0 && dist[1]==0 && dist[2]==0){
        for(unsigned i=0,j=2;i<3;j=i++)
            if(!split(cells,project(wall,t[i]),project(wall,t[j])))return 0;
        return 1;
    }
    Vec crossings[3];unsigned n=0;
    for(unsigned i=0,j=2;i<3;j=i++){
        if(dist[i]==0)crossings[n++]=t[i];
        if((dist[i]<0 && dist[j]>0)||(dist[i]>0 && dist[j]<0))
            crossings[n++]=add(t[i],scale(sub(t[j],t[i]),dist[i]/(dist[i]-dist[j])));
    }
    return n!=2 || split(cells,project(wall,crossings[0]),project(wall,crossings[1]));
}
/* Coordinates perpendicular to the first winding ray. A ray can only
   cross a triangle if its projected point is inside both coordinate ranges.
   Keeping the same projection for samples and geometry allows comparisons
   of rounded floats; detailed edge/plane tests still use double precision. */
static RayPoint ray_point(Vec v)
{
    return (RayPoint){(float)(v.x-v.y*(.5029/.7754)),(float)(v.z-v.y*(.3811/.7754))};
}
static int ray_misses(RayPoint p,RayPoint a,RayPoint b,RayPoint c)
{
    return (p.x<a.x && p.x<b.x && p.x<c.x) || (p.x>a.x && p.x>b.x && p.x>c.x) ||
           (p.y<a.y && p.y<b.y && p.y<c.y) || (p.y>a.y && p.y>b.y && p.y>c.y);
}
static int winding(const Caster *c,Vec sample,int *total)
{
    static const Vec ray[]={{.5029,.7754,.3811},{-.2967,.8123,.9717},{.9109,-.2901,.4427}};
    RayPoint p=ray_point(sample);
    for(unsigned attempt=0;attempt<sizeof ray/sizeof *ray;attempt++){
        int count=0,tied=0;
        for(unsigned j=0;j<c->ni;j+=3){
            const uint16_t *ix=c->indices+j;
            if(!attempt && ray_misses(p,c->ray_points[ix[0]],c->ray_points[ix[1]],c->ray_points[ix[2]]))continue;
            Vec a=c->vertices[ix[0]],u=sub(c->vertices[ix[1]],a);
            Vec v=sub(c->vertices[ix[2]],a),s=sub(sample,a);
            Vec h=cross(ray[attempt],v);double det=dot(u,h);
            if(fabs(det)<1e-14)continue;
            double x=dot(s,h)/det;if(x< -1e-10 || x>1+1e-10)continue;
            Vec q=cross(s,u);double y=dot(ray[attempt],q)/det;
            if(y< -1e-10 || x+y>1+1e-10 || dot(v,q)/det<=1e-9)continue;
            if(x<1e-10 || y<1e-10 || 1-x-y<1e-10){tied=1;break;}
            count+=det<0 ? 1:-1;
        }
        if(!tied){*total=count;return 1;}
    }
    return 0;
}
/* Every long edge must use the same breakpoints as the cells on its other
   side. GE independently rounds projected vertices to 1/16 pixel, so a
   vertex partway along a world-space edge can land off the projected edge. */
typedef struct {double along;Point p;} Breakpoint;
static int coincident(Point a,Point b)
{return fabs(a.x-b.x)<=epsilon && fabs(a.y-b.y)<=epsilon;}
/* Convex neighbors with identical winding for every placement can share one fan.
   Joining only a complete reversed edge gives a constructive union: no polygon
   is filled across a gap or across a region with a different caster. */
static Polygon *join_polygons(const Polygon *a,const Polygon *b,int *failed)
{
    for(unsigned i=0;i<a->count;i++)for(unsigned j=0;j<b->count;j++){
        unsigned end=(i+1)%a->count,other=(j+1)%b->count;
        if(!coincident(a->p[i],b->p[other]) || !coincident(a->p[end],b->p[j]))continue;
        if(a->count>UINT_MAX-(b->count-2)){*failed=1;return NULL;}
        unsigned n=a->count+(b->count-2);
        Polygon *p=polygon(n);if(!p){*failed=1;return NULL;}
        for(unsigned k=0;k<a->count;k++)p->p[p->count++]=a->p[(end+k)%a->count];
        for(unsigned k=1;k+1<b->count;k++)p->p[p->count++]=b->p[(other+k)%b->count];
        for(unsigned k=0;k<n;k++){
            if(line(p->p[(k+n-1)%n],p->p[k],p->p[(k+1)%n])< -1e-10){
                free(p);return NULL;
            }
        }
        /* Restore just the extreme points on straight sections; the conforming
           pass then inserts the endpoints actually used by remaining neighbors. */
        for(unsigned k=0;k<p->count && p->count>3;){
            n=p->count;Point x=p->p[(k+n-1)%n],y=p->p[k],z=p->p[(k+1)%n];
            if(fabs(line(x,y,z))>1e-10){k++;continue;}
            memmove(p->p+k,p->p+k+1,(n-1-k)*sizeof(Point));p->count--;
        }
        return p;
    }
    return NULL;
}
static int combine(Cells *cells,ShadowWallSections *out,unsigned first)
{
    ShadowWallCell *states=out->cells+first;int failed=0;
    for(unsigned i=0;i<cells->count;i++)for(unsigned j=i+1;j<cells->count;){
        ShadowWallCell a=states[i],b=states[j];
        if(a.term_count!=b.term_count || (a.term_count &&
           memcmp(out->terms+a.first_term,out->terms+b.first_term,a.term_count*sizeof *out->terms))){j++;continue;}
        Polygon *p=join_polygons(cells->p[i],cells->p[j],&failed);
        if(failed)return 0;
        if(!p){j++;continue;}
        free(cells->p[i]);free(cells->p[j]);cells->p[i]=p;
        unsigned n=--cells->count;
        memmove(cells->p+j,cells->p+j+1,(n-j)*sizeof *cells->p);
        memmove(states+j,states+j+1,(n-j)*sizeof *states);
        out->cell_count--;j=i+1;
    }
    return 1;
}
/* The same canonical coordinates survive unprojection and conversion to floats
   on both sides of each shared edge. Return the interior points in edge order. */
static unsigned edge_breakpoints(Point a,Point b,const Point *points,unsigned count,
                                 Breakpoint *breaks)
{
    double dx=b.x-a.x,dy=b.y-a.y,len2=dx*dx+dy*dy;
    if(len2<=epsilon*epsilon)return 0;
    unsigned n=0;
    double limit=epsilon*sqrt(len2);
    for(unsigned j=0;j<count;j++){
        Point p=points[j];double ex=p.x-a.x,ey=p.y-a.y;
        if(fabs(dx*ey-dy*ex)>limit || coincident(a,p) || coincident(b,p))continue;
        double t=dx*ex+dy*ey;
        if(t<=0 || t>=len2)continue;
        unsigned k=n++;
        while(k && breaks[k-1].along>t){breaks[k]=breaks[k-1];k--;}
        breaks[k]=(Breakpoint){t,p};
    }
    return n;
}
/* A boundary anchor works when every opposite segment forms a genuine
   triangle. Otherwise use an interior fan so even a straight side with
   multiple breakpoints retains all of its individual raster edges. */
static unsigned choose_anchor(const Point *ring,unsigned count)
{
    for(unsigned anchor=0;anchor<count;anchor++){
        unsigned i=(anchor+1)%count,j=(i+1)%count;
        for(;j!=anchor;i=j,j=(j+1)%count){
            Point a=ring[i],b=ring[j];
            if(line(a,b,ring[anchor])<=epsilon*hypot(b.x-a.x,b.y-a.y))break;
        }
        if(j==anchor)return anchor;
    }
    return count;
}
static int conform_cells(Cells *cells)
{
    if(cells->count<=1)return 1;
    unsigned max_points=0;
    for(unsigned i=0;i<cells->count;i++){
        if(cells->p[i]->count>UINT_MAX-max_points)return 0;
        max_points+=cells->p[i]->count;
    }
    if((uint64_t)max_points*sizeof(Breakpoint)>SIZE_MAX)return 0;
    Point *points=malloc(max_points*sizeof *points),*ring=NULL;
    Breakpoint *breaks=malloc(max_points*sizeof *breaks);
    unsigned capacity=0,n=0;
    int ok=0;
    if(!points || !breaks)goto done;
    for(unsigned i=0;i<cells->count;i++){
        Polygon *poly=cells->p[i];
        for(unsigned j=0;j<poly->count;j++){
            unsigned k=0;while(k<n && !coincident(points[k],poly->p[j]))k++;
            if(k==n)points[n++]=poly->p[j];
            else poly->p[j]=points[k];
        }
    }
    for(unsigned i=0;i<cells->count;i++){
        Polygon *p=cells->p[i];Point center={0,0};unsigned count=0;
        int changed=0;
        for(unsigned j=0;j<p->count;j++){
            Point a=p->p[j],b=p->p[(j+1)%p->count];center.x+=a.x;center.y+=a.y;
            unsigned inserted=edge_breakpoints(a,b,points,n,breaks);
            if(inserted>=UINT_MAX-count ||
               !grow((void **)&ring,&capacity,count+1+inserted,sizeof *ring))goto done;
            ring[count++]=a;
            for(unsigned k=0;k<inserted;k++)ring[count++]=breaks[k].p;
            if(inserted)changed=1;
            else if(j && j+1<p->count){
                double len=hypot(b.x-a.x,b.y-a.y);
                if(len>epsilon && fabs(line(a,b,p->p[0]))<=epsilon*len)changed=1;
            }
        }
        if(!changed)continue;
        unsigned anchor=choose_anchor(ring,count);
        if(anchor==count && count>UINT_MAX-2)goto done;
        Polygon *ready=polygon(count+(anchor==count ? 2:0));
        if(!ready)goto done;
        unsigned j=anchor;
        if(anchor==count){
            ready->p[ready->count++]=(Point){center.x/p->count,center.y/p->count};j=0;
        }
        for(unsigned k=0;k<count;k++,j=(j+1)%count)ready->p[ready->count++]=ring[j];
        if(anchor==count)ready->p[ready->count++]=ready->p[1];
        free(p);cells->p[i]=ready;
    }
    ok=1;
done:
    free(ring);free(breaks);free(points);return ok;
}
static int emit_vertices(Builder *build,ShadowWallCell *cell,const Plane *wall,const Polygon *fan)
{
    ShadowWallSections *out=&build->out;
    if(fan->count>UINT_MAX-out->vertex_count ||
       !grow((void **)&out->vertices,&build->vertex_capacity,out->vertex_count+fan->count,sizeof *out->vertices))return 0;
    cell->first_vertex=out->vertex_count;cell->vertex_count=fan->count;
    for(unsigned i=0;i<fan->count;i++){
        Vec v=unproject(wall,fan->p[i]);float *dst=out->vertices[out->vertex_count++];
        dst[0]=(float)v.x;dst[1]=(float)v.y;dst[2]=(float)v.z;
    }
    return 1;
}
static int classify(Builder *build,ShadowWallFace face,const Plane *wall,const Polygon *polygon,
                    const Caster *casters,unsigned count)
{
    ShadowWallSections *out=&build->out;
    if(!grow((void **)&out->cells,&build->cell_capacity,out->cell_count+1,sizeof *out->cells))return 0;
    ShadowWallCell cell={face,0,0,out->term_count,0};
    Point center={0,0};
    for(unsigned i=0;i<polygon->count;i++){center.x+=polygon->p[i].x;center.y+=polygon->p[i].y;}
    center.x/=polygon->count;center.y/=polygon->count;
    /* Evaluate the opaque receiver from just inside its front face. This
       resolves a source cap that lies exactly on the receiver plane. */
    Vec sample=sub(unproject(wall,center),scale(wall->normal,1e-7));
    for(unsigned i=0;i<count;i++){
        if(!overlaps(casters[i].bounds,(Box){sample,sample}))continue;
        int signed_count;if(!winding(&casters[i],sample,&signed_count))return 0;
        if(!signed_count)continue;
        if(signed_count<SHRT_MIN || signed_count>SHRT_MAX ||
           !grow((void **)&out->terms,&build->term_capacity,out->term_count+1,sizeof *out->terms))return 0;
        out->terms[out->term_count++]=(ShadowWallTerm){casters[i].placement,signed_count};cell.term_count++;
    }
    out->cells[out->cell_count++]=cell;return 1;
}
static Vec caster_vertex(const LevelShadow *bank,unsigned placement,unsigned i)
{
    const ShadowCityPlacement *p=bank->placements+placement;
    const float (*v)[3]=(const void *)(bank->city_image+bank->models[p->model].vertices);
    return transform(p->matrix,(Vec){v[i][0],v[i][1],v[i][2]});
}
/* GE snaps projected endpoints to a 1/16-pixel grid. A subdivided outer
   edge can therefore land just inside the exact receiver's depth stamp.
   Cover the perimeter with the true coplanar section on either side. The
   convex hull of triangle + square guarantees a full one-unit margin and
   bounds even acute corner extensions to sqrt(2) units. */
static Polygon *receiver_perimeter(const Plane *wall,const Vec t[3],int expand)
{
    if(!expand){
        Polygon *p=polygon(3);
        if(p)for(unsigned i=0;i<3;i++)p->p[p->count++]=project(wall,t[i]);
        return p;
    }
    Point corners[12],hull[24];unsigned count=0,n=0;
    for(unsigned i=0;i<3;i++){
        Point p=project(wall,t[i]);
        for(unsigned j=0;j<4;j++){
            Point q={p.x+(j&1 ? SHADOW_WALL_GUARD_WIDTH:-SHADOW_WALL_GUARD_WIDTH),
                     p.y+(j&2 ? SHADOW_WALL_GUARD_WIDTH:-SHADOW_WALL_GUARD_WIDTH)};
            unsigned k=count++;
            while(k && (corners[k-1].x>q.x || (corners[k-1].x==q.x && corners[k-1].y>q.y))){
                corners[k]=corners[k-1];k--;
            }
            corners[k]=q;
        }
    }
    for(unsigned i=0;i<count;i++){
        while(n>=2 && line(hull[n-2],hull[n-1],corners[i])<=0)n--;
        hull[n++]=corners[i];
    }
    unsigned lower=n;
    for(int i=(int)count-2;i>=0;i--){
        while(n>lower && line(hull[n-2],hull[n-1],corners[i])<=0)n--;
        hull[n++]=corners[i];
    }
    Polygon *p=polygon(n-1);
    if(p){p->count=n-1;memcpy(p->p,hull,p->count*sizeof *p->p);}
    return p;
}
enum Perimeter { EXACT, CHECK_PARTIAL, EXPANDED };
static int bake_face(Builder *builder,const Stage *stage,const LevelShadow *bank,
                     ShadowWallFace face,const Box *bounds,Caster *casters,enum Perimeter mode)
{
    if(face.object>=stage->h->n_obj || face.batch>=stage->h->n_batch)return 0;
    const JgsObj *object=stage->obj+face.object;
    const JgsBatch *batch=stage->batch+face.batch;
    if(face.batch<object->first_batch || face.batch-object->first_batch>=object->n_batch ||
       face.face>=batch->n_idx/3)return 0;
    const uint16_t *ix=stage_batch_indices(stage,batch)+3*face.face;
    const JgsVert *vertices=stage_batch_vertices(stage,batch);
    const StageInstance *instance=stage_object_instance(stage,face.object);
    Vec t[3];
    for(unsigned i=0;i<3;i++){
        if(ix[i]>=batch->n_vert)return 0;
        const JgsVert *v=vertices+ix[i];t[i]=(Vec){v->x,v->y,v->z};
        if(instance)t[i]=transform(instance->matrix,t[i]);
    }
    Vec u=sub(t[1],t[0]),normal=cross(u,sub(t[2],t[0]));
    double nlength=sqrt(dot(normal,normal));
    if(nlength<=epsilon)return 1;
    Plane wall={.origin=t[0],.u=scale(u,1./sqrt(dot(u,u))),.normal=scale(normal,1./nlength),.bounds={t[0],t[0]}};
    wall.v=cross(wall.normal,wall.u);extend(&wall.bounds,t[1]);extend(&wall.bounds,t[2]);
    unsigned active=0;Cells cells={0};int ok=0;
    if(!grow((void **)&cells.p,&cells.capacity,1,sizeof *cells.p))goto done;
    cells.p[0]=receiver_perimeter(&wall,t,mode==EXPANDED);if(!cells.p[0])goto done;cells.count=1;
    if(mode==EXPANDED)for(unsigned i=0;i<cells.p[0]->count;i++)
        extend(&wall.bounds,unproject(&wall,cells.p[0]->p[i]));
    double gap[SHADOW_CITY_MAX_VERTICES];
    for(unsigned i=0;i<bank->city->placements;i++){
        if(!overlaps(bounds[i],wall.bounds))continue;
        const ShadowCityModel *m=bank->models+bank->placements[i].model;
        if(m->nv>SHADOW_CITY_MAX_VERTICES)goto done;
        Caster *c=casters+active++;c->bounds=bounds[i];c->placement=i;c->ni=m->ni;
        c->indices=(const void *)(bank->city_image+m->indices);
        c->vertices=malloc(m->nv*(sizeof *c->vertices+sizeof *c->ray_points));if(!c->vertices)goto done;
        c->ray_points=(RayPoint *)(c->vertices+m->nv);
        for(unsigned j=0;j<m->nv;j++){
            Vec pos=caster_vertex(bank,i,j);c->vertices[j]=pos;
            c->ray_points[j]=ray_point(pos);
            double d=dot(sub(pos,wall.origin),wall.normal);gap[j]=fabs(d)<epsilon ? 0:d;
        }
        for(unsigned j=0;j<c->ni;j+=3){
            const uint16_t *ix=c->indices+j;
            double dist[3]={gap[ix[0]],gap[ix[1]],gap[ix[2]]};
            if((dist[0]>0 && dist[1]>0 && dist[2]>0)||(dist[0]<0 && dist[1]<0 && dist[2]<0))continue;
            Vec tri[3]={c->vertices[ix[0]],c->vertices[ix[1]],c->vertices[ix[2]]};
            if(!cut_triangle(&cells,&wall,tri,dist))goto done;
        }
    }
    unsigned first=builder->out.cell_count;
    for(unsigned i=0;i<cells.count;i++)if(!classify(builder,face,&wall,cells.p[i],casters,active))goto done;
    if(mode==CHECK_PARTIAL){
        const ShadowWallCell *base=builder->out.cells+first;
        for(unsigned i=1;i<cells.count;i++){
            const ShadowWallCell *other=base+i;
            if(base->term_count!=other->term_count || (base->term_count &&
               memcmp(builder->out.terms+base->first_term,builder->out.terms+other->first_term,
                      base->term_count*sizeof *builder->out.terms))){
                ok=2;goto done;
            }
        }
    }
    if(!combine(&cells,&builder->out,first) || !conform_cells(&cells))goto done;
    for(unsigned i=0;i<cells.count;i++)
        if(!emit_vertices(builder,builder->out.cells+first+i,&wall,cells.p[i]))goto done;
    ok=1;
done:
    for(unsigned i=0;i<active;i++)free(casters[i].vertices);
    close_cells(&cells);return ok;
}
void shadow_wall_sections_free(ShadowWallSections *out)
{
    if(!out)return;
    free(out->cells);free(out->vertices);free(out->terms);memset(out,0,sizeof *out);
}
static int build_sections(ShadowWallSections *out,const Stage *stage,const LevelShadow *bank,
                          const ShadowWallFace *faces,unsigned count,int guard)
{
    if(!out || !stage || !stage->h || !bank || !bank->city || (count && !faces))return 0;
    if(!count){shadow_wall_sections_free(out);return 1;}
    unsigned placements=bank->city->placements;
    Builder builder={0};Box *bounds=calloc(placements,sizeof *bounds);
    Box *model_bounds=calloc(bank->city->models,sizeof *model_bounds);
    Caster *casters=calloc(placements,sizeof *casters);int ok=0;
    if((placements && (!bounds || !casters)) || (bank->city->models && !model_bounds))goto done;
    /* A shared model only needs one bounds scan. PSP double arithmetic is
       software-based, so inspect the native floats first and transform just
       eight corners per placement. Detailed sections still use doubles. */
    for(unsigned i=0;i<bank->city->models;i++){
        const ShadowCityModel *m=bank->models+i;
        const float (*v)[3]=(const void *)(bank->city_image+m->vertices);
        float lo[3],hi[3];memcpy(lo,v[0],sizeof lo);memcpy(hi,lo,sizeof hi);
        for(unsigned j=1;j<m->nv;j++)for(unsigned k=0;k<3;k++){
            if(v[j][k]<lo[k])lo[k]=v[j][k];
            if(v[j][k]>hi[k])hi[k]=v[j][k];
        }
        model_bounds[i]=(Box){{lo[0],lo[1],lo[2]},{hi[0],hi[1],hi[2]}};
    }
    for(unsigned i=0;i<placements;i++){
        const ShadowCityPlacement *p=bank->placements+i;
        Box box=model_bounds[p->model];
        Vec a=transform(p->matrix,box.low);
        bounds[i]=(Box){a,a};
        for(unsigned j=1;j<8;j++){
            Vec corner={j&1 ? box.high.x:box.low.x,j&2 ? box.high.y:box.low.y,j&4 ? box.high.z:box.low.z};
            extend(bounds+i,transform(p->matrix,corner));
        }
    }
    free(model_bounds);model_bounds=NULL;
    for(unsigned i=0;i<count;i++){
        unsigned cells=builder.out.cell_count,terms=builder.out.term_count;
        int status=bake_face(&builder,stage,bank,faces[i],bounds,casters,guard ? CHECK_PARTIAL:EXACT);
        if(status==2){
            /* No vertices have been emitted. Rebuild this partial face against
               its extended bounds; a caster can touch just the added apron. */
            builder.out.cell_count=cells;builder.out.term_count=terms;
            status=bake_face(&builder,stage,bank,faces[i],bounds,casters,EXPANDED);
        }
        if(!status)goto done;
    }
    trim((void **)&builder.out.cells,builder.out.cell_count,builder.cell_capacity,sizeof *builder.out.cells);
    trim((void **)&builder.out.vertices,builder.out.vertex_count,builder.vertex_capacity,sizeof *builder.out.vertices);
    trim((void **)&builder.out.terms,builder.out.term_count,builder.term_capacity,sizeof *builder.out.terms);
    shadow_wall_sections_free(out);*out=builder.out;ok=1;
done:
    free(casters);free(bounds);free(model_bounds);
    if(!ok)shadow_wall_sections_free(&builder.out);
    return ok;
}

int shadow_wall_sections_build(ShadowWallSections *out,const Stage *stage,const LevelShadow *bank,
                               const ShadowWallFace *faces,unsigned count)
{return build_sections(out,stage,bank,faces,count,0);}
int shadow_wall_sections_build_guarded(ShadowWallSections *out,const Stage *stage,const LevelShadow *bank,
                                       const ShadowWallFace *faces,unsigned count)
{return build_sections(out,stage,bank,faces,count,1);}
