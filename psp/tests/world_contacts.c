#include <assert.h>
#include <stdio.h>
#include "source_body.h"
static unsigned old_boxes,new_boxes;
static int counted_box(const float *box,const float *sphere)
{old_boxes++;return source_body_box_sphere(box,sphere);}
static void counted_prepare(SourceBodyBoxPrepared *p,const float *box)
{new_boxes++;source_body_box_prepare(p,box);}
#define source_body_box_sphere counted_box
#define source_body_box_prepare counted_prepare
#include "pathworld.c"
#undef source_body_box_sphere
#undef source_body_box_prepare
#include "pathplayer.c"
#include "world_contacts_reference.inc"
PlayerBodyNode PLAYER_BODY[16][20];
unsigned char test_groups[20] __asm__("jgr_data_mixed_traffic_contact_h__groups_0_groups")={1,2,3,1,2,3,1,2,3,1,2,3,1,2,3,1,2,3,1,2};
static PlayerBodyGeometry geometry;
/* This fixture isolates the preexisting narrow phase; full real-pose
   deferred-history coverage lives in test_vehicle_contacts.py. */
int player_body_snapshot_capture(const Player *p,PlayerBodySnapshot *s){(void)p;(void)s;assert(0);return -1;}
int player_body_snapshot_origins(const PlayerBodySnapshot *s,unsigned mask,float out[20][3]){(void)s;(void)mask;(void)out;assert(0);return -1;}
const PlayerBodyGeometry *player_body_geometry(const Player *p,unsigned mask)
{assert(mask==0xfffff);return p->pose_valid ? &geometry:NULL;}
void player_motion_angles(const Player *p,int32_t a[3]){a[0]=0;a[1]=(int32_t)(p->yaw*1000);a[2]=0;}
float player_fsca_sin(int angle){return sinf((unsigned)angle%65536*(6.283185307179586f/65536));}
int player_bam_atan2(float y,float x){return (int)(atan2f(y,x)*10430.37835f);}
static void boxes(PathWorld *w,unsigned tick)
{
    w->count=tick%19==0 ? 0:tick%7==0 ? 64:4;w->defer_bodies=tick%2;
    for(unsigned i=0;i<64;i++) {
        unsigned slot=(i*17+tick)%64;w->order[i]=slot;PathInstance *p=w->slots+slot;
        *p=(PathInstance){.active=1,.body_valid=1,.steps=1,.body_flags=24};
        p->task.handle=0x20000000u|((tick+1)<<6)|slot;
        float x=i<4 ? (int)i-2.f:((int)i-32)*20.f,z=sinf(tick*.03125f)*5.f;
        float scale=i%3==0 ? 0.f:2.f;
        for(unsigned v=0;v<8;v++) {
            /* Source box topology: bottom ring followed by top ring. */
            static const float unit[8][3]={{-1,-1,-1},{1,-1,-1},{1,-1,1},{-1,-1,1},{-1,1,-1},{1,1,-1},{1,1,1},{-1,1,1}};
            p->body[v*3]=x+unit[v][0]*scale;p->body[v*3+1]=-unit[v][1]*scale;p->body[v*3+2]=z+unit[v][2]*scale;
        }
        p->body_center[0]=x;p->body_center[2]=z;p->body_old_center[0]=x-.125f;p->body_old_center[2]=z-.25f;
        memcpy(p->body_bounds,p->body_center,12);p->body_bounds[3]=4;
        memcpy(p->body_coarse,p->body_bounds,16);
        if(tick%23==0 && i==1)p->body[7]=NAN;
        if(tick%29==0 && i==2)p->active=0;
    }
}
int main(void)
{
    pathplayer_near_mode(0);
    PathWorld *w=calloc(1,sizeof *w);assert(w);Player p={.pose_valid=1};
    PathPlayerContacts a={0},b={0};unsigned contacts=0,checks=0;
    for(unsigned bone=0;bone<20;bone++)PLAYER_BODY[0][bone].attribute=bone;
    for(unsigned tick=0;tick<640;tick++) {
        boxes(w,tick);p.yaw=tick*.125f;p.portal_translation[0]=tick%37==0 ? 10.f:0.f;
        p.pose_valid=tick%41!=0;
        for(unsigned bone=0;bone<20;bone++) {
            float x=sinf(tick*.0625f)+bone*.125f,z=cosf(tick*.03125f)*4.f;
            geometry.matrices[bone][3]=x;geometry.matrices[bone][7]=bone*.03125f;geometry.matrices[bone][11]=z;
            memcpy(geometry.spheres[bone],(float[4]){x,bone*.03125f,z,bone%5 ? 1.5f:0.f},16);
        }
        int na=reference_pathplayer_sample(&a,w,&p),nb=pathplayer_sample(&b,w,&p);
        assert(na==nb && !memcmp(&a,&b,sizeof a));contacts+=a.contacts;checks++;
        PathBodyQuery query;pathworld_body_query_begin(&query);
        for(unsigned k=0;k<20;k++) {
            PathBodyHit ha[64],hb[64];memset(ha,0,sizeof ha);memset(hb,0,sizeof hb);
            unsigned cap=1+tick%64;float *s=geometry.spheres[k];
            na=pathworld_candidate_contacts(w,NULL,0,s,s,a.previous[k],k,1,0x7ef,ha,cap);
            nb=pathworld_candidate_contacts_prepared(w,NULL,0,s,s,a.previous[k],k,1,0x7ef,hb,cap,&query);
            assert(na==nb && !memcmp(ha,hb,sizeof ha));checks++;
        }
    }
    assert(contacts && new_boxes<old_boxes);free(w);
    printf("world contact checks passed comparisons=%u contacts=%u box preparations=%u->%u\n",checks,contacts,old_boxes,new_boxes);return 0;
}
