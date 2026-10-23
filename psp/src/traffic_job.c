#define JGR_SCALAR_SOURCE_TRANSFORM 1
#include "traffic_job.h"
#include "source_trs.h"
#include <stddef.h>
#include <string.h>
unsigned traffic_job_header_bytes(unsigned count)
{return (offsetof(TrafficMeJob,objects)+count*sizeof(TrafficMeObject)+63u)&~63u;}
void traffic_job_grip(const unsigned char *grips,const PathObject *p,float out[12])
{
    float m[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};const float one[3]={1,1,1};
    source_trs_apply(p->pos,p->rotation,one,m,player_fsca_sin);
    const float *anchor=(const float *)(grips+16+p->type*160)+36;
    memcpy(out,m,12*sizeof(float));
    for(int r=0;r<3;r++)out[r*4+3]=(float)((double)m[r*4]*anchor[0]+(double)m[r*4+1]*anchor[1]+(double)m[r*4+2]*anchor[2]+m[r*4+3]);
}
int traffic_job_step(TrafficMeJob *j)
{
    if(j->failed || j->index>=j->count)return 1;
    TrafficMeObject *o=j->objects+j->index;
    PathObject *p=&j->current;
    switch(j->phase++) {
    case 0: {
        PathObjectInput in={.sound_blocked=1};memcpy(in.player,j->player,12);
        *p=o->task;
        if(p->state==0 || p->state==1) {
            CharPose pose={.scl={1,1,1}};
            /* Invalid start=10000 inherits the preceding OLD root context,
               just as pathworld_tick does; collision keys never replace it. */
            if(p->frame<(float)p->frames){j->context_motion=o->motion;j->context_frame=p->frame;}
            if(!j->context_motion || !scene_sample_njs(j->source,j->context_motion,j->context_frame,0,0,&pose)) {
                j->failed=1;return 1;
            }
            memcpy(in.position,pose.pos,12);memcpy(in.rotation,pose.ang,12);
        }
        memcpy(o->position,in.position,12);memcpy(o->rotation,in.rotation,12);
        /* Sound changes pulse/scale/armed/sound only. CPU replays that small
           state step with real allocation results in original event order. */
        o->integrate=!!(pathobject_tick(p,&in)&PATH_INTEGRATE);
        if(!o->integrate){j->index++;j->phase=0;break;}
        o->detail=traffic_distance2(p->pos,j->player)<j->radius2;
        break;
    }
    case 1:
        if(o->body_valid && pathcoll_body_bound(j->source,o->node[1],o->motion,p->frame,o->coarse))j->failed=1;
        break;
    case 2:
        if(o->detail && o->ntri && j->nvertices+o->nvertices<=TRAFFIC_ME_VERTICES && j->ntri+o->ntri<=TRAFFIC_ME_TRIANGLES) {
            o->vertex=j->nvertices;o->triangle=j->ntri;
            if(pathcoll_sample(j->source,o->node[0],o->motion,p->frame,j->vertices+o->vertex*3,o->nvertices,NULL)!=(int)o->nvertices)j->failed=1;
            else {o->surface_ready=1;j->nvertices+=o->nvertices;j->ntri+=o->ntri;}
        }
        break;
    case 3:
        if(o->surface_ready && pathcoll_surfaces(j->source,o->node[0],j->vertices+o->vertex*3,o->nvertices,j->triangles+o->triangle,o->ntri)!=(int)o->ntri)j->failed=1;
        break;
    case 4:
        if(j->grips && o->slip_source && o->detail) {
            traffic_job_grip(j->grips,p,o->grip);o->grip_valid=1;
        }
        j->index++;j->phase=0;break;
    }
    return j->failed || j->index>=j->count;
}
