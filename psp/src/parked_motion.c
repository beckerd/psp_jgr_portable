#include "parked_motion.h"
#include "source_probe.h"
#include "source_trs.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Idle placements use the normal immutable SET grid. Only a contacted prop
   acquires spring state and a matching pair of moving collision buffers. */
typedef struct {
    float velocity[2],force[2],base_model[16];
    int32_t angle[3];
    int handle,buffer,last_moved,display_tilted;
    ColTri geometry[];
} ParkedSpring;

typedef struct ParkedPlacement ParkedPlacement;
struct ParkedPlacement {
    const ColTri *local;
    unsigned char *corner_source;
    int first,count;
    float position[3];
    int32_t base[3];
    ParkedSpring *spring;
    ParkedPlacement *next,*registered_next;
    unsigned char resident,contact,queued,owns_corner_source;
};

struct ParkedMotion {
    Collision *world;
    ParkedPose pose;
    void *context;
    float maximum,divisor,damping,restoring,settle;
    unsigned count,moving_surfaces;
    ParkedPlacement *awake,*registered;
    ParkedPlacement records[];
};

static const float unit[3]={1,1,1};

/* One byte addresses any corner in a block of 64 triangles. Record an
   earlier identical position, or 255 for the first transform. The largest
   authored car has 62 triangles. Larger meshes use independent blocks. */
enum { CORNER_BLOCK=64, NEW_CORNER=255 };
static unsigned char *map_corners(const ColTri *local,int count)
{
    if(count<2)return NULL;
    unsigned char *map=malloc(3u*count);
    if(!map)return NULL;
    unsigned reused=0;
    for(int start=0;start<count;start+=CORNER_BLOCK) {
        unsigned char slots[256];memset(slots,NEW_CORNER,sizeof slots);
        int n=count-start;if(n>CORNER_BLOCK)n=CORNER_BLOCK;
        for(int i=0;i<n;i++)for(int v=0;v<3;v++) {
            const float *point=local[start+i].v+3*v;
            uint32_t hash=jgr_float_bits(point[0])*0x9e3779b1u;
            hash=(hash^jgr_float_bits(point[1]))*0x85ebca6bu;
            hash=(hash^jgr_float_bits(point[2]))*0xc2b2ae35u;
            unsigned slot=(hash^(hash>>16)^(hash>>24))&255;
            while(slots[slot]!=NEW_CORNER) {
                unsigned prior=slots[slot];
                const float *candidate=local[start+(prior>>2)].v+3*(prior&3);
                if(!memcmp(point,candidate,3*sizeof(float)))break;
                slot=(slot+1)&255;
            }
            map[(start+i)*3+v]=slots[slot];
            if(slots[slot]==NEW_CORNER)slots[slot]=(unsigned char)((i<<2)|v);
            else reused++;
        }
    }
    if(!reused){free(map);return NULL;}
    return map;
}

ParkedMotion *parked_motion_create(Collision *world,unsigned placements,
    const float tuning[5],ParkedPose pose,void *context)
{
    if(!world || !tuning || !placements ||
       (SIZE_MAX-sizeof(ParkedMotion))/placements<sizeof(ParkedPlacement))return NULL;
    for(unsigned i=0;i<5;i++)if(!isfinite(tuning[i]) || tuning[i]<=0.f)return NULL;
    ParkedMotion *s=calloc(1,sizeof *s+placements*sizeof *s->records);
    if(s) {
        s->world=world;s->count=placements;s->pose=pose;s->context=context;
        s->maximum=tuning[0];s->divisor=tuning[1];s->damping=tuning[2];
        s->restoring=tuning[3];s->settle=tuning[4];
    }
    return s;
}

int parked_motion_place(ParkedMotion *s,unsigned index,int first,const ColTri *local,
    int count,const float position[3],const int32_t base[3])
{
    if(!s || index>=s->count || !local || !position || !base || count<=0 ||
       count>COL_SURFACE_TRIANGLES || first<s->world->nbase || first>s->world->ntri-count)return 0;
    ParkedPlacement *p=s->records+index;
    if(p->local)return 0;
    p->local=local;p->first=first;p->count=count;p->resident=1;
    memcpy(p->position,position,sizeof p->position);memcpy(p->base,base,sizeof p->base);
    ParkedPlacement *same=s->registered;
    while(same && (same->local!=local || same->count!=count))same=same->registered_next;
    if(same)p->corner_source=same->corner_source;
    else {p->corner_source=map_corners(local,count);p->owns_corner_source=1;}
    p->registered_next=s->registered;s->registered=p;
    return 1;
}

static int at_base(const ParkedPlacement *p)
{return !memcmp(p->base,p->spring->angle,sizeof p->base);}

static void restore_pose(ParkedMotion *s,ParkedPlacement *p)
{
    if(!s->pose)return;
    s->pose(s->context,(unsigned)(p-s->records),p->spring->base_model);
}

/* Retire while the world and its appended range are still alive. */
static void retire(ParkedMotion *s,ParkedPlacement *p)
{
    if(!p->spring)return;
    if(p->spring->handle) {
        col_surface_remove(s->world,p->spring->handle);
        s->moving_surfaces--;
        if(p->resident)col_parked_resident(s->world,p->first,p->count,1);
        if(p->spring->display_tilted)restore_pose(s,p);
    }
    free(p->spring);p->spring=NULL;
}

int parked_motion_resident(ParkedMotion *s,unsigned index,int resident)
{
    if(!s || index>=s->count)return 0;
    ParkedPlacement *p=s->records+index;
    if(!p->local)return 0;
    resident=!!resident;
    if(p->resident!=resident) {
        p->resident=resident;
        if(!resident) {
            if(p->queued) {
                ParkedPlacement **q=&s->awake;
                while(*q!=p)q=&(*q)->next;
                *q=p->next;p->queued=0;p->next=NULL;
            }
            p->contact=0;retire(s,p);
        }
        col_parked_resident(s->world,p->first,p->count,resident);
    }
    return 1;
}

void parked_motion_contact(ParkedMotion *s,int triangle)
{
    if(!s || triangle<s->world->nbase ||
       (triangle>=s->world->ntri && !s->moving_surfaces))return;
    for(ParkedPlacement *p=s->registered;p;p=p->registered_next) {
        if(!p->resident)continue;
        int handle=p->spring ? p->spring->handle:0;
        int first=handle ? handle:p->first;
        if((unsigned)triangle-(unsigned)first>=(unsigned)p->count)continue;
        p->contact=1;
        if(!p->queued){p->next=s->awake;s->awake=p;p->queued=1;}
        return;
    }
}

int parked_motion_awake(const ParkedMotion *s){return s && s->awake;}

static float clamp(float value,float limit)
{return value>limit ? limit:value< -limit ? -limit:value;}

/* Port of 0916fa/0918b4. Multiple body and foot reports set the same latch.
   The new angular displacement is truncated to BAM each integration step. */
static int step(const ParkedMotion *s,const ParkedPlacement *p,ParkedSpring *spring,const float player[3])
{
    if(p->contact) {
        float delta[3],local[3],inverse_yaw[16];
        for(int k=0;k<3;k++)delta[k]=player[k]-p->position[k];
        int32_t angles[3]={0,(int32_t)(0u-(unsigned)p->base[1]),0};
        source_trs((const float[3]){0},angles,unit,inverse_yaw);
        source_point(inverse_yaw,delta,local);
        float length=probe_fipr(local,local);
        if(length>0.f) {
            float inverse=1.f/sqrtf(length);
            for(unsigned j=0;j<2;j++) {
                float direction=local[j ? 0:2]*inverse;
                spring->force[j]=clamp(spring->force[j]+(direction*s->maximum)/s->divisor,s->maximum);
            }
        }
    }
    float total=((fabsf(spring->velocity[0])+fabsf(spring->force[0]))+
                  fabsf(spring->velocity[1]))+fabsf(spring->force[1]);
    if(total<s->settle) {
        memset(spring->velocity,0,sizeof spring->velocity);
        memset(spring->force,0,sizeof spring->force);return 0;
    }
    for(unsigned j=0;j<2;j++) {
        unsigned axis=j ? 2:0;
        spring->velocity[j]=clamp((spring->velocity[j]+spring->force[j])*s->damping,s->maximum);
        spring->angle[axis]=(int32_t)((float)spring->angle[axis]+spring->velocity[j]);
        spring->force[j]=s->restoring*(float)(p->base[axis]-spring->angle[axis]);
    }
    return 1;
}

static int transform_geometry(const ColTri *local,int count,const float model[16],ColTri *out,
                              const unsigned char *map,ColSurfaceBounds *bounds)
{
    int valid=1;
    if(bounds)for(int k=0;k<3;k++){bounds->low[k]=INFINITY;bounds->high[k]=-INFINITY;}
#if defined(__PSP__) && !defined(JGR_SCALAR_SOURCE_TRANSFORM)
    RenderMathState saved;render_math_begin(&saved);
#endif
    for(int i=0;i<count;i++) {
        out[i].surf=local[i].surf;out[i].mask=local[i].mask;
        out[i].dbl=local[i].dbl;out[i].src=4;
        for(int v=0;v<3;v++) {
            float *dest=out[i].v+3*v;
            unsigned prior=map ? *map++:NEW_CORNER;
            if(prior==NEW_CORNER) {
                source_point_owned(model,local[i].v+3*v,dest);
                if(bounds)for(int k=0;k<3;k++) {
                    float x=dest[k];
                    if(!isfinite(x))valid=0;
                    if(x<bounds->low[k])bounds->low[k]=x;
                    if(x>bounds->high[k])bounds->high[k]=x;
                }
            } else {
                int tri=(i&~(CORNER_BLOCK-1))+(int)(prior>>2);
                memcpy(dest,out[tri].v+3*(prior&3),3*sizeof(float));
            }
        }
    }
#if defined(__PSP__) && !defined(JGR_SCALAR_SOURCE_TRANSFORM)
    render_math_end(&saved);
#endif
    return valid;
}

int parked_motion_append(Collision *world,const ColTri *local,int count,const float model[16])
{
    if(!world || !model || count<0 || (count && !local))return -1;
    ColTri triangles[32];
    while(count) {
        int n=count<32 ? count:32;
        transform_geometry(local,n,model,triangles,NULL,NULL);
        int err=col_append(world,triangles,n);
        if(err)return err;
        local+=n;count-=n;
    }
    return 0;
}

static int publish(ParkedMotion *s,ParkedPlacement *p)
{
    ParkedSpring *spring=p->spring;
    ColTri *before=spring->geometry+spring->buffer*p->count;
    ColTri *now=spring->geometry+(spring->buffer^1)*p->count;
    float model[16];source_trs(p->position,spring->angle,unit,model);
    ColSurfaceBounds bounds;
    if(!transform_geometry(p->local,p->count,model,now,p->corner_source,spring->handle ? &bounds:NULL))return 0;
    if(spring->handle) {
        if(!col_surface_advance_rigid(s->world,spring->handle,now,p->count,&bounds))return 0;
    } else {
        /* First impact starts from the exact surface the skater touched.
           This also respects the collision world's logical-to-physical map. */
        for(int i=0;i<p->count;i++) {
            const ColTri *current,*unused;
            if(col_contact(s->world,p->first+i,&current,&unused)!=1)return 0;
            before[i]=*current;
        }
        spring->handle=col_surface_add(s->world,now,before,p->count);
        if(!spring->handle)return 0;
        s->moving_surfaces++;
        source_trs(p->position,p->base,unit,spring->base_model);
        col_parked_resident(s->world,p->first,p->count,0);
    }
    spring->buffer^=1;spring->last_moved=1;spring->display_tilted=!at_base(p);
    if(s->pose)s->pose(s->context,(unsigned)(p-s->records),model);
    return 1;
}

static int tick_placement(ParkedMotion *s,ParkedPlacement *p,const float player[3])
{
    /* Standing directly over the pivot creates no impulse. Keep that common
       continuing ground contact allocation-free, including its first tick. */
    ParkedSpring initial;
    ParkedSpring *spring=p->spring;
    if(!spring){
        memset(&initial,0,sizeof initial);memcpy(initial.angle,p->base,sizeof p->base);spring=&initial;
    }
    int32_t pitch=spring->angle[0],roll=spring->angle[2];
    int running=step(s,p,spring,player);
    if(!p->spring){
        if(!running)return 0;
        p->spring=malloc(sizeof *spring+2u*p->count*sizeof(ColTri));
        if(!p->spring)return 0;
        memcpy(p->spring,&initial,sizeof initial);spring=p->spring;
    }
    if(spring->angle[0]!=pitch || spring->angle[2]!=roll) {
        if(publish(s,p))return 1;
        /* Registration can fail under memory or surface-slot pressure.
           Keep visible and physical geometry together at the authored pose. */
        retire(s,p);return 0;
    }
    if(spring->last_moved) {
        ColTri *now=spring->geometry+spring->buffer*p->count;
        if(!col_surface_advance_rigid(s->world,spring->handle,now,p->count,NULL)){retire(s,p);return 0;}
        spring->last_moved=0;
    }
    /* The source's settle test zeroes force and speed, not quantized angles.
       A residual tilted pose keeps its geometry without more spring ticks. */
    if(!running && at_base(p))retire(s,p);
    return running;
}

void parked_motion_tick(ParkedMotion *s,const float player[3])
{
    if(!s || !player)return;
    ParkedPlacement **q=&s->awake;
    while(*q) {
        ParkedPlacement *p=*q;
        int running=tick_placement(s,p,player);
        p->contact=0;
        if(running)q=&p->next;
        else {*q=p->next;p->queued=0;p->next=NULL;}
    }
}

const float *parked_motion_base_matrix(const ParkedMotion *s,unsigned index)
{
    if(!s || index>=s->count)return NULL;
    const ParkedPlacement *p=s->records+index;
    return p->spring && p->spring->display_tilted ? p->spring->base_model:NULL;
}

void parked_motion_free(ParkedMotion **owner)
{
    if(!owner || !*owner)return;
    ParkedMotion *s=*owner;
    for(unsigned i=0;i<s->count;i++){
        ParkedPlacement *p=s->records+i;retire(s,p);
        if(p->owns_corner_source)free(p->corner_source);
    }
    free(s);*owner=NULL;
}
