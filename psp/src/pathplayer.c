#include "pathplayer.h"
#include "player_body.h"
#include "traffic_contact.h"
#include "diagnostics.h"
#if defined(__PSP__) && JGR_VEHICLE_NEAR_PROBE
#include <pspkernel.h>
#define CONTACT_CLOCK() sceKernelGetSystemTimeLow()
#else
#define CONTACT_CLOCK() 0u
#endif
static int vehicle_near_enabled=JGR_VEHICLE_NEAR;
static unsigned vehicle_contact_work[12];
void pathplayer_near_mode(int enabled){vehicle_near_enabled=!!enabled;}
void pathplayer_totals(unsigned out[12]){memcpy(out,vehicle_contact_work,sizeof vehicle_contact_work);}
static void pathplayer_resolve_previous(PathPlayerContacts *s)
{
    if(s->valid && s->previous_deferred) {
        unsigned started=CONTACT_CLOCK();
        if(player_body_snapshot_origins(&s->deferred,0xfffff,s->previous)!=20)s->valid=0;
        vehicle_contact_work[6]++;vehicle_contact_work[11]+=CONTACT_CLOCK()-started;
    }
    s->previous_deferred=0;
}
int pathplayer_sample(PathPlayerContacts *s,const PathWorld *w,const Player *p)
{
    if(!s || !w || !p)return -1;
    vehicle_contact_work[0]++;
    s->contacts=s->limbs=s->handle=s->group=0;s->speed=0;s->mode=-1;s->yaw=0;
    if(!w->count){s->valid=0;s->previous_deferred=0;return 0;}
    if(vehicle_near_enabled) {
        unsigned started=CONTACT_CLOCK();
        float reach=2.f*player_body_reach(p),low[3],high[3];
        const float position[3]={p->x,p->y,p->z};unsigned handles[PATHWORLD_CAPACITY];
        for(unsigned k=0;k<3;k++){low[k]=position[k]-reach;high[k]=position[k]+reach;}
        /* Twice the conservative actor reach encloses the original union
           of current limb centres +/- twice their sphere radii. Unknown
           poses/bounds fall through to the exact existing query. */
        int far=isfinite(reach) && !pathworld_body_candidates(w,low,high,handles);
        vehicle_contact_work[8]+=CONTACT_CLOCK()-started;
        if(far) {
            started=CONTACT_CLOCK();
            int valid=player_body_snapshot_capture(p,&s->deferred)==20;
            vehicle_contact_work[7]++;vehicle_contact_work[11]+=CONTACT_CLOCK()-started;
            if(!valid){s->valid=0;s->previous_deferred=0;return -2;}
            s->valid=s->previous_deferred=1;s->samples++;vehicle_contact_work[1]++;
            return 0;
        }
    }
    pathplayer_resolve_previous(s);
    /* No body query occurs below: consume the shared immutable geometry
       directly, including spheres already prepared by street contacts. */
    unsigned started=CONTACT_CLOCK();vehicle_contact_work[2]++;
    const PlayerBodyGeometry *body=player_body_geometry(p,0xfffff);
    vehicle_contact_work[9]+=CONTACT_CLOCK()-started;
    if(!body){s->valid=0;return -2;}
    started=CONTACT_CLOCK();
    const float (*m)[16]=body->matrices,(*spheres)[4]=body->spheres;
    float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
    PathBodyHit nearest={0};unsigned nearest_order=UINT32_MAX,nearest_bone=20;
    for(unsigned bone=0;bone<20;bone++){
        const float *sphere=spheres[bone];
        if(sphere[3]>0)for(int r=0;r<3;r++) {
            float lo=sphere[r]-2.f*sphere[3],hi=sphere[r]+2.f*sphere[3];
            if(lo<low[r])low[r]=lo;
            if(hi>high[r])high[r]=hi;
        }
    }
    unsigned handles[PATHWORLD_CAPACITY];
    unsigned candidates=pathworld_body_candidates(w,low,high,handles);
    vehicle_contact_work[4]+=candidates;
    PathBodyQuery query;pathworld_body_query_begin(&query);
    unsigned char order_by_slot[PATHWORLD_CAPACITY];
    for(unsigned i=0;i<w->count;i++)order_by_slot[w->order[i]]=(unsigned char)i;
    for(unsigned bone=0;bone<20;bone++){
        const PlayerBodyNode *node=&PLAYER_BODY[p->pose_model][bone];
        /* All 320 source descriptor +48 contact anchors are zero (asserted
           by the exporter). Sphere offsets can be nonzero and are separate. */
        float center[3]={m[bone][3],m[bone][7],m[bone][11]};
        const float *sphere=spheres[bone];
        if(!s->valid)memcpy(s->previous[bone],center,12);
        else for(int k=0;k<3;k++)s->previous[bone][k]+=p->portal_translation[k];
        if(sphere[3]>0){
            vehicle_contact_work[3]++;
            PathBodyHit hits[PATHWORLD_CAPACITY];
            int n=pathworld_candidate_contacts_prepared(w,handles,candidates,sphere,center,s->previous[bone],node->attribute,1,0x7ef,hits,PATHWORLD_CAPACITY,&query);
            for(int i=0;i<n;i++){
                const PathBodyHit *h=hits+i;if(h->contact.other_flags!=24)continue;
                unsigned order=order_by_slot[h->handle&(PATHWORLD_CAPACITY-1)];
                if(!s->contacts || h->distance<nearest.distance ||
                   (h->distance==nearest.distance && (order<nearest_order || (order==nearest_order && bone<nearest_bone)))){
                    nearest=*h;nearest_order=order;nearest_bone=bone;
                }
                unsigned group=traffic_limb_group(node->attribute);
                s->group=!s->group ? group:s->group==group ? group:1;
                if(h->contact.other_speed>s->speed)s->speed=h->contact.other_speed;
                s->contacts++;s->limbs|=1u<<bone;
            }
        }
        memcpy(s->previous[bone],center,12);
    }
    s->valid=1;s->samples++;
    if(s->contacts){
        /* 0559ac rotates (0,0,-10) by Rx * Rz * Ry using the travel
           angles, not the independently smoothed render/body angles. */
        const float zero[3]={0},one[3]={1,1,1};int32_t a[3],axis[3]={0};
        float root[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        player_motion_angles(p,a);
        for(int i=0;i<3;i++){
            int k=i==0 ? 0:i==1 ? 2:1;axis[k]=a[k];
            source_trs_apply(zero,axis,one,root,player_fsca_sin);axis[k]=0;
        }
        float forward[3]={-10*root[2],-10*root[6],-10*root[10]};
        s->handle=nearest.handle;
        s->mode=traffic_contact_direction(&nearest.contact,s->group,forward,player_bam_atan2,&s->yaw);
    }
    vehicle_contact_work[5]+=s->contacts;vehicle_contact_work[10]+=CONTACT_CLOCK()-started;
    return (int)s->contacts;
}
