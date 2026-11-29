#include <assert.h>
#include "../src/collide.c"
#include "npc.h"
#include "npc_visibility.h"
#include "group_data.h"
#include "source_trs.h"
static unsigned transforms;
static void counted_point(const float *m,const float *v,float *out){transforms++;source_point(m,v,out);}
#define NPC_VEHICLE_POINT counted_point
#include "npc_vehicle_collision.h"
/* Arbitrary pitched/rotated fixture placement. Disc geometry and patch
 * order are checked independently before this runtime test is compiled. */
float player_fsca_sin(int32_t angle){return sinf((angle&65535)*(6.283185307179586f/65536.f));}
static unsigned state_tests;
static int counted_active(NpcVehicleCollision *s,int i,int active,const float *m)
{state_tests++;return npc_vehicle_collision_active(s,i,active,m);}
#define npc_vehicle_collision_active counted_active
#include "lifecycle.inc"

int main(int argc,char **argv)
{
    assert(argc>=2);Collision world={0};
    NpcVehicleCollision *s=npc_vehicle_collision_load(&world,argv[1],2);assert(s);
    float matrix[16];int32_t angle[3]={1024,16384,-512};
    source_trs((float[3]){120,7,-55},angle,(float[3]){1,1,1},matrix);
    float roots[2][16];memcpy(roots[0],matrix,sizeof matrix);s->cars[0].actor=7;
    source_trs((float[3]){-200,0,90},(int32_t[3]){0,32768,0},(float[3]){1,1,1},matrix);
    memcpy(roots[1],matrix,sizeof matrix);s->cars[1].actor=13;assert(!transforms);
    assert(s->cars[0].actor==7 && s->cars[1].actor==13);
    assert(!s->cars[0].handle && !s->cars[1].handle && world.ntri==0);
    assert(npc_vehicle_collision_active(s,0,1,roots[0]));int first=s->cars[0].handle;
    assert(transforms==18);ColTri before[NPC_BENZ_TRIANGLES];memcpy(before,s->cars[0].triangles,sizeof before);
    for(int tick=0;tick<1000;tick++)assert(npc_vehicle_collision_active(s,0,1,roots[0]));
    assert(transforms==18);assert(s->cars[0].handle==first && !memcmp(before,s->cars[0].triangles,sizeof before));
    int tested=0;
    for(int i=0;i<NPC_BENZ_TRIANGLES;i++) {
        const ColTri *t=s->cars[0].triangles+i;
        float a[3],b[3],normal[3],u[3],v[3],center[3];
        for(int k=0;k<3;k++){u[k]=t->v[3+k]-t->v[k];v[k]=t->v[6+k]-t->v[k];center[k]=(t->v[k]+t->v[k+3]+t->v[k+6])/3.f;}
        normal[0]=u[1]*v[2]-u[2]*v[1];normal[1]=u[2]*v[0]-u[0]*v[2];normal[2]=u[0]*v[1]-u[1]*v[0];
        float length=sqrtf(normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2]);
        if(length<.001f)continue;
        for(int k=0;k<3;k++){normal[k]/=length;a[k]=center[k]+normal[k]*.25f;b[k]=center[k]-normal[k]*.25f;}
        ColHit hit;assert(col_probe(&world,a,b,3,&hit));assert(hit.surf==56 && hit.mask==3);
        const ColTri *current,*previous;assert(col_contact(&world,hit.tri,&current,&previous)==2 && !previous);
        ColBodyHit body[32];assert(col_body(&world,a,b,b,.5f,3,body,32)>0);
        tested++;
    }
    assert(tested>=28);
    assert(npc_vehicle_collision_active(s,0,0,NULL));const ColTri *current,*previous;
    assert(!col_contact(&world,first,&current,&previous) && !s->cars[0].triangles);
    assert(npc_vehicle_collision_active(s,0,1,roots[0]) && s->cars[0].handle!=first);
    assert(npc_vehicle_collision_active(s,1,1,roots[1]));
    npc_vehicle_collision_free(s);
    for(int i=0;i<COL_SURFACE_CAPACITY;i++)assert(!world.surfaces[i].n);
    Ped actors[2]={0};NpcSquad squad={0};Npcs npcs={0};
    npcs.p=actors;npcs.count=2;npcs.squads=&squad;npcs.nsquads=1;
    npcs.vehicle_collision=npc_vehicle_collision_load(&world,argv[1],2);assert(npcs.vehicle_collision);
    for(int i=0;i<2;i++) {
        npcs.vehicle_collision->cars[i].actor=i;
        memcpy(actors[i].parked.matrix,roots[i],sizeof roots[i]);actors[i].type=29;actors[i].pose=1;actors[i].list=1001;actors[i].seen=1;
    }
    npcs_set_list(&npcs,1001,1); /* spawning must clear stale visibility */
    assert(!actors[0].seen && !npcs.vehicle_collision->cars[0].handle);
    /* Spawn after the NPC tick. Neither missing input nor the uninitialized
       player-proximity flag is a camera rejection. The source cone controls
       the reveal and hence the solid independently of a PSP viewport edge. */
    JgcHeader vehicle_header={0};
    NpcVisibility cone=npc_visibility_params(0x3555,player_fsca_sin);
    npcs.vehicle_cone_tan=cone.cone_tan;npcs.vehicle_cone_inverse_cos=cone.cone_inverse_cos;
    parked_police_matrix(actors,(float[3]){0,0,0});
    assert(fabsf(actors[0].parked.center[1]-5.6096f)<.001f && fabsf(actors[0].parked.center[2]-13.9448f)<.001f);
    float view[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    view[3]=-actors[0].parked.center[0];view[7]=-actors[0].parked.center[1];
    view[11]=-actors[0].parked.center[2]-50.f;
    assert(parked_benz_model(&npcs,actors,view)<0 && !actors[0].seen);
    npcs.police_vehicles.h=&vehicle_header;
    assert(parked_benz_model(&npcs,actors,NULL)<0 && !actors[0].seen);
    for(int frame=0;frame<90;frame++) {
        actors[0].near=frame!=0;
        assert(parked_benz_model(&npcs,actors,view)<0 && actors[0].visible && !actors[0].seen);
        npcs_vehicle_collision_sync(&npcs);
        assert(!npcs.vehicle_collision->cars[0].handle);
    }
    float edge=50.f*cone.cone_tan+33.f/cone.cone_inverse_cos;
    view[3]=edge-1.f;assert(parked_benz_model(&npcs,actors,view)<0 && !actors[0].seen);
    view[3]=edge+1.f;assert(parked_benz_model(&npcs,actors,view)<0 && !actors[0].visible && actors[0].seen);
    npcs_vehicle_collision_sync(&npcs);
    int visible_handle=npcs.vehicle_collision->cars[0].handle;
    assert(visible_handle && !npcs.vehicle_collision->cars[1].handle);
    view[3]=0;actors[0].near=0;
    assert(parked_benz_model(&npcs,actors,view)==2 && actors[0].visible);
    view[11]=-actors[0].parked.center[2]-100.f;
    assert(parked_benz_model(&npcs,actors,view)==3);
    view[11]=-actors[0].parked.center[2]-600.f;
    assert(parked_benz_model(&npcs,actors,view)<0 && actors[0].visible);
    view[11]-=1.f;assert(parked_benz_model(&npcs,actors,view)<0 && !actors[0].visible);
    npcs_vehicle_collision_sync(&npcs);assert(npcs.vehicle_collision->cars[0].handle==visible_handle);
    npcs_set_list(&npcs,1001,0);assert(!npcs.vehicle_collision->cars[0].handle);
    npcs_set_list(&npcs,1001,1);assert(!npcs.vehicle_collision->cars[0].handle);
    parked_police_rejected(&npcs,actors);npcs_vehicle_collision_sync(&npcs);
    squad.owner=12;squad.first=0;squad.count=2;npcs_group_delete(&npcs,12);
    assert(!actors[0].active && !npcs.vehicle_collision->cars[0].handle);
    npc_vehicle_collision_free(npcs.vehicle_collision);
    /* Every original mission bank through the actual production loaders,
     * group spawning and deletion. Inactive records retain no world mesh. */
    unsigned authored=0,activated=0;
    for(int bank=2;bank<argc;bank++) {
        Npcs n={0};assert(!npcs_load_groups(&n,argv[bank],&world));
        unsigned points=transforms;assert(!npcs_load_vehicle_models(&n,&world,NULL));
        assert(transforms==points);
        NpcVehicleCollision *c=n.vehicle_collision;
        if(c) {
            authored+=c->count;
            for(int i=0;i<c->count;i++)assert(!c->cars[i].triangles && !c->cars[i].handle);
            for(int q=0;q<n.nsquads;q++) {
                unsigned parent=1000+q;int record=n.squads[q].record;
                /* One record may contain several leaders. Process it once. */
                int seen=0;for(int j=0;j<q;j++)seen|=n.squads[j].record==record;if(seen)continue;
                assert(npcs_group_spawn(&n,record,parent,NULL)>0);
                npcs_vehicle_collision_sync(&n);assert(transforms==points);
                unsigned cars=0;
                for(int i=0;i<c->count;i++) {
                    Ped *p=n.p+c->cars[i].actor;
                    if(p->group_owner==parent){parked_police_rejected(&n,p);cars++;}
                }
                npcs_vehicle_collision_sync(&n);assert(!c->error);
                assert(transforms-points==cars*18);points=transforms;activated+=cars;
                for(int i=0;i<c->count;i++)if(c->cars[i].handle) {
                    const float *m=n.p[c->cars[i].actor].parked.matrix;
                    for(int t=0;t<32;t++)for(int v=0;v<3;v++) {
                        float reference[3];source_point(m,c->local[c->indices[t][v]],reference);
                        assert(!memcmp(reference,c->cars[i].triangles[t].v+v*3,12));
                    }
                }
                unsigned visits=state_tests;
                for(int tick=0;tick<100;tick++)npcs_vehicle_collision_sync(&n);
                assert(transforms==points && state_tests==visits);
                npcs_group_delete(&n,parent);
                for(int i=0;i<c->count;i++)assert(!c->cars[i].handle && !c->cars[i].triangles);
            }
            /* Capacity stress also enables all authored cars in the bank
             * together, even if ordinary mission events use fewer. */
            for(int i=0;i<c->count;i++)n.p[c->cars[i].actor].active=n.p[c->cars[i].actor].seen=1;
            c->dirty=1;npcs_vehicle_collision_sync(&n);assert(!c->error && transforms-points==(unsigned)c->count*18);
            for(int i=0;i<c->count;i++)assert(c->cars[i].handle && c->cars[i].triangles);
            npc_vehicle_collision_free(c);
        }
        free(n.p);free(n.squads);
    }
    if(argc>2)assert(authored==63 && activated==63);
    /* Exhausted registration must release the attempted allocation and
     * report failure once, never retry expensive preparation each tick. */
    ColTri plane={.v={0,0,0,0,0,1,1,0,0},.mask=3};int handles[COL_SURFACE_CAPACITY];
    for(int i=0;i<COL_SURFACE_CAPACITY;i++){handles[i]=col_surface_add(&world,&plane,NULL,1);assert(handles[i]);}
    s=npc_vehicle_collision_load(&world,argv[1],1);assert(s);
    assert(!npc_vehicle_collision_active(s,0,1,roots[0]) && s->error && !s->cars[0].triangles);
    unsigned points=transforms;
    for(int i=0;i<100;i++)assert(!npc_vehicle_collision_active(s,0,1,roots[0]));
    assert(transforms==points);npc_vehicle_collision_free(s);
    for(int i=0;i<COL_SURFACE_CAPACITY;i++)assert(col_surface_remove(&world,handles[i]));
    col_free(&world);
    printf("Benz: %d authored faces block ray/body probes; fixed geometry, stable handles, respawn and cleanup pass\n",tested);
    if(argc>2)printf("All-level Benz audit: %d banks, %u authored/activated cars, 18 transforms per activation, zero for inactive or steady cars\n",argc-2,authored);
    return 0;
}
