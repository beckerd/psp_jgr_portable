#define main prop_pass_fixture_main
#include "prop_passes.c"
#undef main
/* Host SDK math stand-in. The PSP archive audit separately verifies that
   the old sceGum calls delegate to these same standalone entry points. */
typedef struct {float x,y,z;} ScePspFVector3;
static unsigned sdk_math_calls;
static void gumLoadIdentity(ScePspFMatrix4 *m)
{sdk_math_calls++;memset(m,0,sizeof *m);for(unsigned k=0;k<4;k++)m->m[k*5]=1;}
static void gumTranslate(ScePspFMatrix4 *m,const ScePspFVector3 *p)
{sdk_math_calls++;m->m[12]=p->x;m->m[13]=p->y;m->m[14]=p->z;}
static void gumRotateY(ScePspFMatrix4 *m,float yaw)
{sdk_math_calls++;m->m[0]=m->m[10]=cosf(yaw);m->m[2]=-sinf(yaw);m->m[8]=sinf(yaw);}
#include "set_object_render.h"
StagePedProxyRoof stage_ped_proxy_roofs[63];
StagePedProxyBody stage_ped_proxy_bodies[4];
StagePedProxyBank stage_ped_proxy_banks[2];
static int reference_visible(const JgsObj *o,float x,float y,float z,float yaw,const float planes[6][4])
{
    float c=cosf(yaw),s=sinf(yaw),wx=c*o->cx+s*o->cz+x,wy=o->cy+y,wz=-s*o->cx+c*o->cz+z;
    for(int i=0;i<6;i++)if(planes[i][0]*wx+planes[i][1]*wy+planes[i][2]*wz+planes[i][3]<-o->r)return 0;
    return 1;
}
int main(void)
{
    unsigned char base=0;JgsHeader h={.n_obj=1};JgsObj o={.cx=3,.cy=7,.cz=-4,.r=5};
    Stage city={.base=&base,.h=&h},bank={.base=&base,.h=&h,.obj=&o,.ped_proxy_bank=2};
    stage_ped_proxy_banks[1].kind=2;stage_ped_proxy_bodies[0]=(StagePedProxyBody){{-8,-2,-20},{8,10,20},0};
    stage_prepared.ready=1;stage_prepared.owner=&city;stage_prepared.base=&base;stage_prepared.cullmode=0;
    SetObjectPlacement p;unsigned visible=0,hidden=0,cones=0;
    for(unsigned i=0;i<4096;i++) {
        float x=(int)(i%101)-50,y=(int)(i%17)-8,z=(int)(i%127)-63,yaw=((int)i-2048)*.013f;
        set_object_prepare(&p,i%4,x,y,z,yaw);assert(!((uintptr_t)&p.model&15));
        ScePspFMatrix4 ref;ScePspFVector3 pos={x,y,z};gumLoadIdentity(&ref);gumTranslate(&ref,&pos);gumRotateY(&ref,yaw);
        assert(!memcmp(&ref,&p.model,sizeof ref));
        unsigned before=sdk_math_calls;
        float model[16],expected[16]={0},c=cosf(yaw),s=sinf(yaw);
        expected[0]=expected[10]=c;expected[5]=expected[15]=1;expected[2]=s;expected[8]=-s;expected[3]=x;expected[7]=y;expected[11]=z;
        set_object_model(&p,model);assert(!memcmp(model,expected,sizeof model));
        const float planes[6][4]={{1,0,0,30},{-1,0,0,30},{0,1,0,30},{0,-1,0,30},{0,0,1,30},{0,0,-1,30}};
        int a=reference_visible(&o,x,y,z,yaw,planes),b=set_object_visible(&bank,0,&p,planes);assert(a==b);if(a)visible++;else hidden++;
        stage_ped_proxies=(StagePedProxyState){.city=&city,.base=&base,.eye={100,20,100}};
        stage_ped_proxy_add_object(&city,&bank,0,x,y,z,yaw);StagePedProxyState old=stage_ped_proxies;
        stage_ped_proxies=(StagePedProxyState){.city=&city,.base=&base,.eye={100,20,100}};
        stage_ped_proxy_add_object_rotated(&city,&bank,0,x,y,z,p.co,p.si);
        assert(!memcmp(&old,&stage_ped_proxies,sizeof old));cones+=old.buses;
        assert(sdk_math_calls==before);
    }
    JgsVert mesh[6]={{.x=-1,.y=7,.z=3},{.x=1,.y=5,.z=4},{.x=0,.y=6,.z=7},
                     {.x=4,.y=-5,.z=-8},{.x=10,.y=2,.z=-8},{.x=3,.y=2,.z=4}};
    JgsBatch batches[2]={{.n_vert=3},{.vert_off=3,.n_vert=3}};
    JgsObj objects[2]={{.n_batch=1},{.first_batch=1,.n_batch=1}};
    JgsHeader both={.n_obj=2};Stage models={.h=&both,.obj=objects,.batch=batches,.vert=mesh};
    for(unsigned turn=0;turn<12;turn++){
        set_object_prepare(&p,0,270.f,48.f,-991.f,.53f*turn);
        SetObjectBounds box;set_object_bounds(&box,&models,&p);
        for(unsigned i=0;i<6;i++){
            float v[]={p.x+p.co*mesh[i].x+p.si*mesh[i].z,p.y+mesh[i].y,p.z-p.si*mesh[i].x+p.co*mesh[i].z};
            for(unsigned k=0;k<3;k++)assert(fabsf(v[k]-box.center[k])<box.extent[k]);
        }
    }
    SetObjectBounds invalid;objects[1].flags=JGS_O_INSTANCE;
    set_object_bounds(&invalid,&models,&p);assert(invalid.extent[0]<0);
    assert(visible && hidden && cones);
    printf("static placement replacements=4096 visible=%u hidden=%u proxy_cones=%u draw_sdk_math_calls=0 storage=%u\n",visible,hidden,cones,SET_OBJECT_WORK_BYTES);
    puts("static placement transform/proxy checks passed");return 0;
}
