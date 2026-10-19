#include <assert.h>
#include <stdlib.h>
#include "host_hud_tables.h"
static unsigned trigs,allocations,snapshots,draws,starts,stops,finished,visible=1;
static void *checked_calloc(size_t n,size_t c){allocations++;return calloc(n,c);}
#define calloc checked_calloc
#include "street_props_test.c"
#undef calloc
PlayerBodyNode PLAYER_BODY[16][20] __asm__("jgr_ptr_player_body_PLAYER_BODY");
float test_small[6][4] __asm__("jgr_data_mixed_object_view_h__small_0_small");
int test_spin[3] __asm__("jgr_data_mixed_street_props_c__spin_0_spin");
static PlayerBodyGeometry body;
static int hidden[3];
float player_fsca_sin(int a){trigs++;return sinf((unsigned short)a*(6.2831853071795864769f/65536.f));}
int player_body_snapshot_capture(const Player *p,PlayerBodySnapshot *s){(void)p;(void)s;snapshots++;return 20;}
int player_body_snapshot_origins(const PlayerBodySnapshot *s,unsigned m,float p[20][3]){(void)s;(void)m;(void)p;assert(0);return -1;}
const PlayerBodyGeometry *player_body_geometry(const Player *p,unsigned m){(void)m;body.spheres[0][0]=p->x;body.spheres[0][3]=1;return &body;}
int zone_neighbour(const Zones *z,int a,int b){(void)z;return a==b;}
int stage_prop_bind(Stage *s,unsigned address,const float m[16]){(void)s;(void)m;return address;}
void stage_prop_hide(Stage *s,int h,int v){(void)s;hidden[h]=v;}
int stage_prop_visible(Stage *s,int h,const float p[3],const float e[3],const float f[3],float t){(void)s;(void)h;(void)p;(void)e;(void)f;(void)t;return visible;}
int stage_draw_prop(Stage *s,int h,const float d[16],const float p[3],const float e[3],const float f[3],float t,const float c[16],int pass){(void)s;(void)h;(void)p;(void)e;(void)f;(void)t;(void)c;(void)pass;for(int i=0;i<16;i++)assert(isfinite(d[i]));draws++;return 1;}
int stage_draw_prop_part(Stage *s,int h,unsigned part,const float d[16],const float p[3],const float e[3],const float f[3],float t,const float c[16],int pass){(void)s;(void)h;(void)part;(void)d;(void)p;(void)e;(void)f;(void)t;(void)c;(void)pass;assert(0);return 0;}
unsigned audio_world_sound(int ref,const float p[3]){(void)p;assert(ref==-7);return ++starts;}
void audio_world_stop(unsigned h){assert(h);stops++;}
int audio_world_finished(unsigned h){assert(h);return finished;}
void audio_world_position(unsigned h,const float p[3]){(void)h;(void)p;assert(0);}
int col_sphere(const Collision *c,const float p[3],float r,unsigned m,ColHit *h){(void)c;(void)p;(void)r;(void)m;(void)h;assert(0);return 0;}
int main(void){
    for(int i=0;i<20;i++){PLAYER_BODY[0][i].parent=-1;for(int k=0;k<3;k++)PLAYER_BODY[0][i].scale[k]=1;}
    PLAYER_BODY[0][0].sphere[3]=1;
    Player p={.x=10,.pose_valid=1};Zones z={0};Stage stage={0};StreetProps *s=NULL;
    assert(!street_props_load(&s,1,NULL,&stage));unsigned initial_trigs=trigs;assert(allocations==1 && !s->nanimations);
    StreetPropBody original=s->props[0].body;
    p.x=40;street_props_tick(s,&p,&z,0);assert(!s->nnearby); /* strict 30-unit range */
    p.x=12;street_props_tick(s,&p,&z,0);street_props_contacts(s,&p);assert(!s->contacts); /* tangent */
    p.x=10;street_props_tick(s,&p,&z,0);street_props_contacts(s,&p);assert(s->nactive==1 && s->props[0].phase==STREET_PENDING);
    street_props_tick(s,&p,&z,0);assert(starts==1 && hidden[1] && s->props[0].age==0);
    for(unsigned age=0;age<58;age++){
        assert(s->props[0].age==age && s->props[0].phase==STREET_FLYING);
        unsigned hits=s->contacts;street_props_contacts(s,&p);assert(s->contacts==hits);
        visible=0;street_props_draw(s,NULL,NULL,1,NULL,0);assert(s->props[0].render_dirty);
        visible=1;street_props_draw(s,NULL,NULL,1,NULL,0);assert(!s->props[0].render_dirty);
        float delta[16];memcpy(delta,s->signs[0].delta,64);
        street_props_draw(s,NULL,NULL,1,NULL,1);assert(!memcmp(delta,s->signs[0].delta,64));
        /* An independent point transform checks placement/local composition. */
        float root[16],pose[16],pos[3]={0,street_prop_sign_keys[age].lift,0},one[3]={1,1,1};
        int32_t angle[3]={street_prop_sign_keys[age].pitch,0,street_prop_sign_keys[age].roll};
        unsigned saved=trigs;source_trs(street_prop_places[0].position,street_prop_places[0].angles,one,root);source_trs(pos,angle,one,pose);trigs=saved;
        float point[3]={.5f,2,.25f},rest[3],local[3],expected[3],actual[3];
        source_point(root,point,rest);source_point(pose,point,local);source_point(root,local,expected);source_point(delta,rest,actual);
        for(int k=0;k<3;k++)assert(fabsf(actual[k]-expected[k])<.00001f);
        street_props_tick(s,&p,&z,0);
    }
    assert(!hidden[1] && !s->props[0].hit && s->props[0].phase==STREET_IDLE && s->nactive==1);
    assert(!memcmp(&original,&s->props[0].body,sizeof original));
    for(unsigned cycle=0;cycle<5;cycle++){
        street_props_contacts(s,&p);assert(s->nactive==1);street_props_tick(s,&p,&z,0);
        assert(starts==1);for(unsigned n=0;n<58;n++)street_props_tick(s,&p,&z,0);
    }
    finished=1;street_props_tick(s,&p,&z,0);assert(!s->nactive && stops==1);finished=0;
    p.sound_blocked=1;street_props_contacts(s,&p);street_props_tick(s,&p,&z,0);
    assert(starts==1 && s->props[0].phase==STREET_FLYING);
    assert(!snapshots && trigs==initial_trigs && allocations==1 && s->random==1 && draws==116);
    street_props_tick(s,&p,&z,1);assert(!hidden[1] && !s->props[0].resident && !s->nactive);
    p.sound_blocked=0;street_props_tick(s,&p,&z,0);street_props_contacts(s,&p);street_props_tick(s,&p,&z,0);assert(starts==2);
    street_props_reset(s);assert(stops==2 && !s->nactive && !hidden[1]);street_props_free(&s);assert(!s);
    puts("sign runtime: contacts, 58 poses, cached draw, retrigger, sound ownership and reset passed");
}
