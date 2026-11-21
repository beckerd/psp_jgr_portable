#include <math.h>
#include <string.h>
#include "collision_read.h"
#include "collision_world.h"
static void read_triangle(ColReadGround *q,const ColTri *t,int bounds)
{
    if(bounds)for(int k=0;k<3;k++)
        if((t->v[k]<q->low[k] && t->v[k+3]<q->low[k] && t->v[k+6]<q->low[k]) ||
           (t->v[k]>q->high[k] && t->v[k+3]>q->high[k] && t->v[k+6]>q->high[k]))return;
    unsigned flags=t->dbl&COL_PATCH_REVERSED ? 0:0x40000000u;
    if(t->dbl&COL_PATCH_BIT31)flags|=0x80000000u;
    float raw[9];const float *v=t->v;
    if(t->dbl&COL_PATCH_REVERSED){memcpy(raw,v,12);memcpy(raw+3,v+6,12);memcpy(raw+6,v+3,12);v=raw;}
    SourceProbeHit h;
    if(source_probe_triangle(&q->probe,v,flags,&h) && h.distance<q->best){q->best=h.distance;q->height=h.point[1];}
}
static void read_contact(ColReadGround *q,unsigned id)
{
    const Collision *c=q->world;
    if(id>=(unsigned)c->ntri || col_parked_absent(c,(int)id))return;
    if(c->alias)id=c->alias16 ? ((const unsigned short *)c->alias)[id]:((const unsigned *)c->alias)[id];
    read_triangle(q,c->tri+id,1);
}
void col_read_ground_begin(ColReadGround *q,const Collision *c,float x,float y,float z)
{
    memset(q,0,sizeof *q);q->world=c;q->height=y;q->best=INFINITY;q->cell=-1;
    float a[3]={x,y+20.f,z},b[3]={x,(y+20.f)-60.f,z};
    if(!c || !source_probe_setup(&q->probe,a,b)){q->phase=3;return;}
    for(int k=0;k<3;k++){q->low[k]=floorf(fminf(a[k],b[k]));q->high[k]=ceilf(fmaxf(a[k],b[k]));}
    const ColSource *s=c->source;
    if(!s){q->phase=1;return;}
    float xa=floorf(q->low[0]/128.f),xb=floorf(q->high[0]/128.f);
    float za=floorf(q->low[2]/128.f),zb=floorf(q->high[2]/128.f);
    if(xb<s->xmin || xa>s->xmax || zb<s->zmin || za>s->zmax){q->phase=1;return;}
    q->x=q->xmin=xa<s->xmin?s->xmin:(int)xa;q->xmax=xb>s->xmax?s->xmax:(int)xb;
    q->z=za<s->zmin?s->zmin:(int)za;q->zmax=zb>s->zmax?s->zmax:(int)zb;
}
int col_read_ground_step(ColReadGround *q)
{
    const Collision *c=q->world;
    for(unsigned work=0;work<32 && q->phase<3;work++) {
        if(q->phase==0) {
            const ColSource *s=c->source;
            if(q->first<q->last){read_contact(q,q->first++);continue;}
            if(q->entry<q->entry_end) {
                const ColEntry *e=s->entries+q->entry++;
                unsigned key=(((q->x&0x1fe0)>>5)|((q->z&0x1fe0)<<3))&65535;
                if(e->key!=key || !e->mask || e->ymin>q->high[1] || e->ymax<q->low[1])continue;
                const ColPatch *p=s->patches+e->patch;int inside=1;
                for(int k=0;k<3;k++)
                    if(q->probe.center[k]<p->low[k]-q->probe.radius || q->probe.center[k]>p->high[k]+q->probe.radius ||
                       (q->probe.start[k]<p->low[k] && q->probe.end[k]<p->low[k]) ||
                       (q->probe.start[k]>p->high[k] && q->probe.end[k]>p->high[k]))inside=0;
                if(inside){q->first=e->first;q->last=e->first+p->count;}continue;
            }
            if(q->cell>=0 && ++q->x>q->xmax){q->x=q->xmin;q->z++;}
            if(q->z>q->zmax){q->phase=1;q->cell=-1;continue;}
            q->cell=(q->z&31)*32+(q->x&31);q->entry=s->starts[q->cell];q->entry_end=s->starts[q->cell+1];
        } else if(q->phase==1) {
            if(q->cell<0) {
                if(!c->tri || c->gw<=0 || c->gh<=0 || !(c->cell>0.f) ||
                   (!(c->world_grid && c->world_grid->active) && (!c->cellstart || !c->cellidx))){q->phase=2;continue;}
                double x=((double)q->probe.start[0]-c->x0)/c->cell,z=((double)q->probe.start[2]-c->z0)/c->cell;
                if(x<0 || x>=c->gw || z<0 || z>=c->gh){q->phase=2;continue;}
                q->cell=(int)z*c->gw+(int)x;
                if(c->world_grid && c->world_grid->active)q->word=q->bits=0;
                else {q->at=c->cellstart[q->cell];q->end=c->cellstart[q->cell+1];}
            }
            if(c->world_grid && c->world_grid->active) {
                const ColWorldGrid *g=c->world_grid;
                if(q->bits){unsigned b=__builtin_ctz(q->bits);q->bits&=q->bits-1;read_contact(q,(q->word-1)*32+b);}
                else if(q->word<g->words)q->bits=g->bits[(unsigned)q->cell*g->words+q->word++];
                else q->phase=2;
            } else if(q->at<q->end)read_contact(q,col_grid_index(c,q->at++));else q->phase=2;
        } else {
            if(!c->surfaces || q->slot==COL_SURFACE_CAPACITY){q->phase=3;continue;}
            const ColSurface *s=c->surfaces+q->slot;
            if(!q->triangle)for(int k=0;k<3;k++)
                if(fmaxf(q->probe.start[k],q->probe.end[k])<s->low[k] || fminf(q->probe.start[k],q->probe.end[k])>s->high[k]){q->triangle=s->n;break;}
            if(q->triangle<s->n)read_triangle(q,s->current+q->triangle++,0);
            else {q->slot++;q->triangle=0;}
        }
    }
    return q->phase==3;
}
