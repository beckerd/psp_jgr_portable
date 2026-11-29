#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "parked_motion.h"
/* The independent setup player already runs the intact source spring.
   Keep it as the oracle for all contact, rebound, and floor-carry samples. */
#define ParkedPlacement NativePlacement
#include "../src/portable_native_objects.c"
#undef ParkedPlacement
static int fail_allocation;
static unsigned allocations;
static void *fixture_malloc(size_t size)
{allocations++;return fail_allocation ? NULL:malloc(size);}
#define malloc fixture_malloc
#include "../src/parked_motion.c"
#undef malloc

float player_fsca_sin(int angle)
{
    static const uint32_t table[]={
#include "../src/portable_hardware_fsca.inc"
    };
    unsigned a=(unsigned)angle&65535;
    float v;memcpy(&v,&table[a&32767],sizeof v);return a>=32768 ? -v:v;
}
float jgr_native_player_fsca_sin(int angle){return player_fsca_sin(angle);}

typedef struct {unsigned changes;int has_matrix;float matrix[16];} Pose;
static void record_pose(void *context,unsigned i,const float *model)
{
    Pose *p=(Pose *)context+i;
    assert(model);p->changes++;p->has_matrix=1;
    memcpy(p->matrix,model,sizeof p->matrix);
}
static int roof(const Collision *world,const float position[3])
{
    float top[3]={position[0]+2,position[1]+48,position[2]+2};
    float bottom[3]={top[0],position[1]-48,top[2]};
    ColHit hit;return col_probe(world,top,bottom,1,&hit) ? hit.tri:-1;
}

static void check_shared_corners(const ColTri *street)
{
    /* Include repeated corners in a triangle, signed zero, later blocks
       and equal positions with different surface and winding attributes. */
    ColTri mesh[130],direct[130],indexed[130];
    for(int i=0;i<130;i++) {
        mesh[i]=(ColTri){.surf=i,.mask=i+1,.dbl=i&3,.src=2};
        for(int v=0;v<3;v++) {
            unsigned key=(i+v)%17;
            mesh[i].v[v*3]=key==0 ? -0.f:key==1 ? 0.f:(float)key;
            mesh[i].v[v*3+1]=(float)(key/3);mesh[i].v[v*3+2]=(float)(key/4);
        }
    }
    memcpy(mesh[0].v+6,mesh[0].v,12);
    Collision c={0};assert(!col_set_world(&c,street,1));
    const float origin[3]={0};const int32_t zero[3]={0};float matrix[16];
    source_trs(origin,zero,unit,matrix);
    assert(!parked_motion_append(&c,mesh,130,matrix));
    ParkedMotion *motion=parked_motion_create(&c,3,(float[5]){1,1,1,1,1},NULL,NULL);
    assert(motion && parked_motion_place(motion,0,1,mesh,130,origin,zero));
    assert(parked_motion_place(motion,1,1,mesh,130,origin,zero));
    const unsigned char *map=motion->records[0].corner_source;
    assert(map && map==motion->records[1].corner_source);
    assert(map[0]==NEW_CORNER && map[1]==NEW_CORNER && map[2]==0);
    unsigned unique=0;for(unsigned i=0;i<390;i++)unique+=map[i]==NEW_CORNER;
    assert(unique==17*2+4);
    for(int i=0;i<12;i++){
        source_trs((float[3]){i*43.f,i*.125f,i*-79.f},
            (int32_t[3]){i*147,i*16021,i*-781},unit,matrix);
        ColSurfaceBounds bounds;
        assert(transform_geometry(mesh,130,matrix,direct,NULL,NULL));
        assert(transform_geometry(mesh,130,matrix,indexed,map,&bounds));
        assert(!memcmp(direct,indexed,sizeof indexed));
        ColSurfaceBounds expected={{INFINITY,INFINITY,INFINITY},{-INFINITY,-INFINITY,-INFINITY}};
        for(int t=0;t<130;t++)for(int v=0;v<9;v++) {
            float x=direct[t].v[v];int k=v%3;
            if(x<expected.low[k])expected.low[k]=x;
            if(x>expected.high[k])expected.high[k]=x;
        }
        assert(!memcmp(&bounds,&expected,sizeof bounds));
        assert(transform_geometry(mesh,130,matrix,indexed,NULL,&bounds));
        assert(!memcmp(&bounds,&expected,sizeof bounds));
    }
    matrix[0]=0.f;matrix[1]=matrix[2]=matrix[3]=-0.f;
    ColSurfaceBounds zeros;
    assert(transform_geometry(mesh,130,matrix,indexed,map,&zeros));
    assert(jgr_float_bits(indexed[0].v[0])==0x80000000u && jgr_float_bits(indexed[0].v[3])==0);
    assert(jgr_float_bits(zeros.low[0])==0x80000000u && jgr_float_bits(zeros.high[0])==0x80000000u);
    /* A finite source transform can still overflow on one homogeneous
       point. Even the no-map fallback must decline publication. */
    matrix[0]=0x1.fffffep127f;
    ColSurfaceBounds invalid;
    assert(!transform_geometry(mesh,130,matrix,indexed,map,&invalid));
    assert(!transform_geometry(mesh,130,matrix,indexed,NULL,&invalid));
    fail_allocation=1;
    assert(parked_motion_place(motion,2,2,mesh+1,129,origin,zero));
    assert(!motion->records[2].corner_source);
    fail_allocation=0;
    parked_motion_free(&motion);col_free(&c);
}

int main(void)
{
    /* Synthetic parameters and geometry make this regression runnable with
       no disc assets. The complete integration uses the disc-derived table. */
    const float tuning[5]={80,2.25f,.93f,.25f,.125f};
    const ColTri local={.v={-36,0,-36,0,0,36,36,0,-36},.mask=3,.surf=2,.src=4};
    ColTri street={.v={-2048,-96,-2048,0,-96,2048,2048,-96,-2048},.mask=3,.surf=1};
    check_shared_corners(&street);
    const float positions[2][3]={{-230,16,18},{120,22,230}};
    const int32_t bases[2][3]={{0,0,0},{679,-5240,-912}};
    {
        Collision chunks={0};ColTri mesh[65];float model[16];
        assert(!col_set_world(&chunks,&street,1));
        source_trs(positions[1],bases[1],unit,model);
        for(int i=0;i<65;i++){mesh[i]=local;mesh[i].surf=i;mesh[i].v[0]+=i;}
        assert(!parked_motion_append(&chunks,mesh,65,model));
        for(int i=0;i<65;i++){
            const ColTri *got,*unused;ColTri expected=mesh[i];
            for(int v=0;v<9;v+=3)source_point(model,mesh[i].v+v,expected.v+v);
            assert(col_contact(&chunks,chunks.nbase+i,&got,&unused)==1 && !memcmp(got,&expected,sizeof expected));
        }
        col_free(&chunks);
    }
    Collision world={0},original={0};
    assert(!col_set_world(&world,&street,1));assert(!col_set_world(&original,&street,1));
    Pose poses[2]={0};ParkedMotion *s=parked_motion_create(&world,3,tuning,record_pose,poses);
    assert(s);
    JgrNativeParked reference={.world=&original,.count=2,.maximum=tuning[0],.divisor=tuning[1],
        .damping=tuning[2],.restoring=tuning[3],.settle=tuning[4]};
    Player actor={0};reference.player=&actor;
    ColTri oracle_buffers[2][2];
    for(unsigned i=0;i<2;i++) {
        NativeParkedObject *o=reference.objects+i;
        o->enabled=1;o->count=1;o->local=(ColTri *)&local;
        o->geometry[0]=oracle_buffers[i];o->geometry[1]=oracle_buffers[i]+1;
        memcpy(o->base,bases[i],12);memcpy(o->angle,bases[i],12);memcpy(o->pos,positions[i],12);
        assert(object_publish(&reference,o,1));
        int first=world.ntri;float base[16];source_trs(positions[i],bases[i],unit,base);
        assert(!parked_motion_append(&world,&local,1,base));
        assert(parked_motion_place(s,i,first,&local,1,positions[i],bases[i]));
    }
    assert(!col_rebuild(&world));assert(!parked_motion_resident(s,2,0));
    parked_motion_contact(s,0);parked_motion_contact(s,-1);assert(!parked_motion_awake(s));
    float player[3];unsigned checked=0;
    for(unsigned frame=0;frame<520;frame++) {
        unsigned i=(frame/8)%2;
        for(int k=0;k<3;k++)player[k]=positions[i][k];
        player[0]+=frame%7-3.f;player[1]+=3;player[2]+=9;
        actor.x=player[0];actor.y=player[1];actor.z=player[2];
        if(frame>=8 && frame<200 && frame%4!=2) {
            int hit=roof(&world,positions[i]);assert(hit>=0);
            int ref_hit=roof(&original,positions[i]);assert(ref_hit==(int)reference.objects[i].handle);
            for(unsigned duplicate=0;duplicate<3;duplicate++){
                parked_motion_contact(s,hit);object_contact(&reference,ref_hit);
            }
        }
        parked_motion_tick(s,player);assert(!object_tick(&reference));
        for(unsigned j=0;j<2;j++) {
            NativeParkedObject *o=reference.objects+j;
            const float *model=parked_motion_base_matrix(s,j);
            int tilted=memcmp(o->angle,o->base,sizeof o->base)!=0;
            assert(!!model==tilted);
            float expected[16];source_trs(o->pos,o->angle,unit,expected);
            if(tilted){
                float base_model[16];source_trs(o->pos,o->base,unit,base_model);
                assert(poses[j].has_matrix);assert(!memcmp(model,base_model,sizeof base_model));
            }
            if(poses[j].has_matrix)assert(!memcmp(poses[j].matrix,expected,sizeof expected));
            const ColTri *current,*previous,*want,*before;
            int id=roof(&world,o->pos),kind=col_contact(&world,id,&current,&previous);
            assert(kind && col_contact(&original,o->handle,&want,&before)==2);
            assert(!memcmp(current,want,sizeof *want));
            assert(!memcmp(previous ? previous:current,before,sizeof *before));
            if(kind==2){assert(id!=1+(int)j);assert(col_parked_absent(&world,1+j));}
            else {assert(id==1+(int)j);assert(!col_parked_absent(&world,1+j));}
            checked++;
        }
    }
    assert(poses[0].changes>30 && poses[1].changes>30);
    assert(!parked_motion_awake(s) && !s->moving_surfaces);
    assert(poses[0].has_matrix && poses[1].has_matrix);

    unsigned prior_allocations=allocations;
    for(unsigned i=0;i<30;i++){
        parked_motion_contact(s,1);
        parked_motion_tick(s,(float[3]){positions[0][0],positions[0][1]+3.f,positions[0][2]});
        assert(!parked_motion_awake(s));
    }
    assert(allocations==prior_allocations);

    /* Allocation and shared slot exhaustion must preserve contact, visuals
       and the ability to retry. Use a flat surface to test both exits. */
    int slot[COL_SURFACE_CAPACITY],changes=poses[0].changes;
    player[0]=positions[0][0]+12;player[1]=positions[0][1];player[2]=positions[0][2];
    fail_allocation=1;parked_motion_contact(s,1);parked_motion_tick(s,player);fail_allocation=0;
    assert(!parked_motion_awake(s) && roof(&world,positions[0])==1 && !s->records[0].spring);
    for(unsigned i=0;i<COL_SURFACE_CAPACITY;i++){slot[i]=col_surface_add(&world,&street,&street,1);assert(slot[i]);}
    parked_motion_contact(s,slot[0]);assert(!parked_motion_awake(s));
    parked_motion_contact(s,1);parked_motion_tick(s,player);
    assert(!parked_motion_awake(s) && !s->moving_surfaces && (int)poses[0].changes==changes);
    assert(roof(&world,positions[0])==1);
    assert(col_surface_remove(&world,slot[2]));
    parked_motion_contact(s,1);parked_motion_tick(s,player);
    int old=roof(&world,positions[0]);assert(old>1 && parked_motion_awake(s));
    assert(parked_motion_resident(s,0,0));
    assert(!parked_motion_awake(s) && roof(&world,positions[0])<0 && !s->records[0].spring);
    parked_motion_contact(s,old);parked_motion_contact(s,1);assert(!parked_motion_awake(s));
    assert(parked_motion_resident(s,0,1) && roof(&world,positions[0])==1);

    /* The last holder of a shared slot can be torn down during motion too. */
    parked_motion_contact(s,2);parked_motion_tick(s,player);
    assert(parked_motion_awake(s));parked_motion_free(&s);
    assert(!s && roof(&world,positions[1])==2);
    float tilted_base[16];source_trs(positions[1],bases[1],unit,tilted_base);
    assert(poses[1].has_matrix && !memcmp(poses[1].matrix,tilted_base,sizeof tilted_base));
    for(unsigned i=0;i<COL_SURFACE_CAPACITY;i++)if(i!=2)assert(col_surface_remove(&world,slot[i]));
    col_free(&world);col_free(&original);
    printf("parked motion checks passed: %u original pose and current/previous collision samples\n",checked);
}
