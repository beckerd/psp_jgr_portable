/* Tanks' solids: the reader of the prepared shape, the pose and the solids a
   level keeps. Every number here is the fixture's own; with a prepared
   tank_solid.bin as the first argument that shape is stood up too. */
#include <assert.h>
#include "../src/collide.c"
#include "source_trs.h"
#include "tank_solid.h"
float player_fsca_sin(int angle){return sinf((angle&65535)*(6.283185307179586f/65536.f));}

static unsigned char file[8192];static size_t file_size;
static void put(const void *data,size_t bytes){assert(file_size+bytes<=sizeof file);memcpy(file+file_size,data,bytes);file_size+=bytes;}
static void put_u32(unsigned v){put(&v,4);}
static void triangle(const float a[3],const float b[3],const float c[3],unsigned surf,unsigned mask,unsigned flags)
{
    ColTri t;memcpy(t.v,a,12);memcpy(t.v+3,b,12);memcpy(t.v+6,c,12);
    t.surf=(unsigned short)surf;t.mask=(unsigned short)mask;t.dbl=(unsigned short)flags;t.src=4;put(&t,sizeof t);
}
/* A box's top (two faces to stand on) and, with `walls`, that many of its
   sides, two triangles each. */
static void box(const float low[3],const float high[3],int walls,unsigned top_surf,unsigned top_mask)
{
    float p[8][3];
    for(int i=0;i<8;i++){p[i][0]=i&1 ? high[0]:low[0];p[i][1]=i&2 ? high[1]:low[1];p[i][2]=i&4 ? high[2]:low[2];}
    triangle(p[2],p[6],p[7],top_surf,top_mask,0);triangle(p[2],p[7],p[3],top_surf,top_mask,2);
    static const unsigned char side[4][4]={{1,0,2,3},{5,1,3,7},{4,5,7,6},{0,4,6,2}}; /* facing outward */
    for(int s=0;s<walls;s++) {
        triangle(p[side[s][0]],p[side[s][1]],p[side[s][2]],1,2,0);
        triangle(p[side[s][0]],p[side[s][2]],p[side[s][3]],1,2,2);
    }
}
static const float origins[3][3]={{.5f,.25f,-.5f},{.25f,3.f,1.f},{0.f,1.f,2.f}};
static const float lows[3][3]={{-4,0,-6},{-2,0,-2},{-.5f,-.5f,0}},highs[3][3]={{4,3,6},{2,2,2},{.5f,.5f,5}};
static const int walls[3]={4,4,1};
static const float corners[8][3]={{-4,0,-6},{-4,5,-6},{-4,5,6},{-4,0,6},{4,0,-6},{4,5,-6},{4,5,6},{4,0,6}};
static void shape_file(unsigned attribute)
{
    file_size=0;put("TNK1",4);
    for(int part=0;part<3;part++) {
        put(origins[part],12);put_u32(2+2*(unsigned)walls[part]);
        box(lows[part],highs[part],walls[part],part==2 ? 3:16,part==2 ? 4:1);
    }
    put_u32(attribute);put(corners,sizeof corners);
}
static void save(const char *name,size_t bytes)
{FILE *f=fopen(name,"wb");assert(f && fwrite(file,1,bytes,f)==bytes && !fclose(f));}
static int loads(const char *name){TankSolidShape shape;return !tank_solid_shape_load(&shape,name);}

/* The same place worked out through the node matrices the models use. */
static void node_point(const TankSolidShape *p,int part,const float local[3],const float place[3],int yaw,int aim,float out[3])
{
    const float one[3]={1,1,1};float m[16];
    source_trs(place,(int32_t[3]){0,yaw,0},one,m);
    source_trs_apply(p->origin[0],(int32_t[3]){0,0,0},one,m,player_fsca_sin);
    if(part>=1)source_trs_apply(p->origin[1],(int32_t[3]){0,aim,0},one,m,player_fsca_sin);
    if(part>=2)source_trs_apply(p->origin[2],(int32_t[3]){0,0,0},one,m,player_fsca_sin);
    source_point(m,local,out);
}
static int surfaces(const Collision *world)
{int n=0;if(world->surfaces)for(int i=0;i<COL_SURFACE_CAPACITY;i++)n+=world->surfaces[i].n!=0;return n;}
/* A probe straight down at a place in a part's own frame. */
static int stands(const Collision *world,const TankSolidShape *p,int part,float x,float z,const float place[3],int yaw,int aim,ColHit *hit)
{
    float local[3]={x,highs[part][1],z},top[3];
    node_point(p,part,local,place,yaw,aim,top);
    float a[3]={top[0],top[1]+1,top[2]},b[3]={top[0],top[1]-.5f,top[2]};
    return col_probe(world,a,b,part==2 ? 4:1,hit) && fabsf(hit->p[1]-top[1])<1e-3f;
}

static void reader(void)
{
    shape_file(9);save("made.bin",file_size);
    TankSolidShape shape;
    assert(!tank_solid_shape_load(&shape,"made.bin"));
    assert(shape.triangles==24 && shape.vertices==8+8+6 && shape.attribute==9);
    assert(shape.first[0]==0 && shape.first[1]==8 && shape.first[2]==16 && shape.first[3]==22);
    assert(!memcmp(shape.origin,origins,sizeof origins) && !memcmp(shape.box,corners,sizeof corners));
    /* A part's triangles name that part's corners only. */
    for(int t=0;t<24;t++)for(int v=0;v<3;v++) {
        int part=t<10 ? 0:t<20 ? 1:2;
        assert(shape.indices[t][v]>=shape.first[part] && shape.indices[t][v]<shape.first[part+1]);
    }
    assert(shape.info[0][0]==16 && shape.info[0][1]==1 && shape.info[1][2]==2 && shape.info[2][0]==1 && shape.info[20][0]==3 && shape.info[20][1]==4);
    /* Cut short anywhere, or with a byte too many, it is no shape. */
    size_t whole=file_size;
    for(size_t n=0;n<whole;n+=7){save("cut.bin",n);assert(!loads("cut.bin"));}
    save("cut.bin",whole-1);assert(!loads("cut.bin"));
    file[file_size++]=0;save("cut.bin",file_size);assert(!loads("cut.bin"));
    assert(!loads("absent.bin"));
    shape_file(9);file[0]='X';save("cut.bin",file_size);assert(!loads("cut.bin"));
    shape_file(0);save("cut.bin",file_size);assert(!loads("cut.bin"));
    shape_file(256);save("cut.bin",file_size);assert(!loads("cut.bin"));
    shape_file(9);memset(file+16,0,4);save("cut.bin",file_size);assert(!loads("cut.bin")); /* a part without triangles */
    shape_file(9);{float bad=NAN;memcpy(file+20+4,&bad,4);}save("cut.bin",file_size);assert(!loads("cut.bin"));
    shape_file(9);{float bad=INFINITY;memcpy(file+4,&bad,4);}save("cut.bin",file_size);assert(!loads("cut.bin"));
    shape_file(9);{float bad=NAN;memcpy(file+file_size-4,&bad,4);}save("cut.bin",file_size);assert(!loads("cut.bin"));
    shape_file(9);file[20+40]=4;save("cut.bin",file_size);assert(!loads("cut.bin")); /* an unknown face flag */
    /* More triangles or corners than a tank's solid has room for. */
    static const float spot[10][3]={{0,0,0},{3,0,1},{1,2,5},{4,1,2},{2,5,0},{6,2,3},{0,4,4},{5,5,5},{7,0,2},{1,6,1}};
    file_size=0;put("TNK1",4);put(origins[0],12);put_u32(63);
    for(int i=0;i<63;i++)triangle(spot[i%10],spot[(i+3)%10],spot[(i+7)%10],1,2,0);
    for(int part=1;part<3;part++){put(origins[part],12);put_u32(1);triangle(lows[0],highs[0],corners[1],1,2,0);}
    put_u32(9);put(corners,sizeof corners);save("cut.bin",file_size);assert(!loads("cut.bin")); /* 65 triangles */
    file_size=0;put("TNK1",4);put(origins[0],12);put_u32(22);
    for(int i=0;i<22;i++){float a[3]={(float)i,0,0},b[3]={(float)i,1,0},c[3]={(float)i,0,1};triangle(a,b,c,1,2,0);}
    for(int part=1;part<3;part++){put(origins[part],12);put_u32(1);triangle(lows[0],highs[0],corners[1],1,2,0);}
    put_u32(9);put(corners,sizeof corners);save("cut.bin",file_size);assert(!loads("cut.bin")); /* 72 corners */
}
static void pose(void)
{
    TankSolidShape shape;assert(!tank_solid_shape_load(&shape,"made.bin"));
    static const int yaws[4]={0,0x2000,-0x5555,0x7001},aims[5]={0,0x1000,-0x3000,0x6000,-0x6000};
    const float place[3]={120,-7,55};
    ColTri out[TANK_SOLID_TRIANGLES];
    for(int y=0;y<4;y++)for(int a=0;a<5;a++) {
        float yaw=yaws[y]*(6.28318530718f/65536.f);
        tank_solid_pose(&shape,place,yaw,aims[a],out);
        for(int t=0;t<shape.triangles;t++) {
            int part=t<10 ? 0:t<20 ? 1:2;
            assert(!memcmp(&out[t].surf,shape.info[t],8));
            for(int v=0;v<3;v++) {
                float want[3];node_point(&shape,part,shape.local[shape.indices[t][v]],place,yaws[y],aims[a],want);
                for(int k=0;k<3;k++)assert(fabsf(out[t].v[v*3+k]-want[k])<2e-3f);
            }
        }
        /* The hull does not turn with the turret; the barrel is carried round. */
        ColTri still[TANK_SOLID_TRIANGLES];tank_solid_pose(&shape,place,yaw,0,still);
        assert(!memcmp(out,still,10*sizeof *out));
        if(aims[a])assert(memcmp(out+10,still+10,10*sizeof *out) && memcmp(out+20,still+20,4*sizeof *out));
        float box[8][3];tank_body_corners(shape.box,place,yaw,box);
        for(int i=0;i<8;i++) {
            const float one[3]={1,1,1};float m[16],want[3];
            source_trs(place,(int32_t[3]){0,yaws[y],0},one,m);source_point(m,shape.box[i],want);
            for(int k=0;k<3;k++)assert(fabsf(box[i][k]-want[k])<2e-3f);
        }
    }
}
static void solids(void)
{
    Collision world={0};ColHit hit;
    assert(!tank_solids_load(NULL,"made.bin") && !tank_solids_load(&world,"absent.bin"));
    TankSolids *s=tank_solids_load(&world,"made.bin");assert(s && !world.surfaces);
    const float place[3]={120,-7,55},other[3]={-300,4,10};
    const int yaw=0x2000;const float turn=yaw*(6.28318530718f/65536.f);
    /* Asking changes nothing in the level. */
    tank_solids_ask(s,7,place,turn,0,0);
    assert(!world.surfaces && s->nasks==1 && !s->posed);
    tank_solids_apply(s);
    assert(surfaces(&world)==1 && s->posed==1 && !s->nasks);
    int handle=s->slots[0].handle;assert(handle && s->slots[0].id==7);
    /* The player stands on the hull, the turret and the barrel, and is
       stopped by the hull's side. */
    assert(stands(&world,&s->shape,0,3,-5,place,yaw,0,&hit) && hit.surf==16);
    const ColTri *current,*previous;assert(col_contact(&world,hit.tri,&current,&previous)==2 && !previous);
    assert(stands(&world,&s->shape,1,1,-1,place,yaw,0,&hit) && hit.surf==16);
    assert(stands(&world,&s->shape,2,0,4,place,yaw,0,&hit) && hit.surf==3);
    {
        float in[3]={0,1,-5},out[3]={-6,1,-5},a[3],b[3];
        node_point(&s->shape,0,in,place,yaw,0,a);node_point(&s->shape,0,out,place,yaw,0,b);
        assert(col_probe(&world,b,a,2,&hit) && hit.surf==1);
    }
    /* A tank that stands is not posed again, however often it asks. */
    for(int tick=0;tick<1000;tick++){tank_solids_ask(s,7,place,turn,0,0);tank_solids_apply(s);}
    assert(s->posed==1 && s->slots[0].handle==handle && surfaces(&world)==1);
    /* Its turret turns for the level only while the caller follows the aim. */
    tank_solids_ask(s,7,place,turn,0x3000,0);tank_solids_apply(s);
    assert(s->posed==1 && stands(&world,&s->shape,2,0,4,place,yaw,0,&hit));
    tank_solids_ask(s,7,place,turn,0x3000,1);tank_solids_apply(s);
    assert(s->posed==2 && s->slots[0].handle==handle);
    assert(stands(&world,&s->shape,2,0,4,place,yaw,0x3000,&hit) && !stands(&world,&s->shape,2,0,4,place,yaw,0,&hit));
    assert(stands(&world,&s->shape,0,3,-5,place,yaw,0x3000,&hit));
    tank_solids_ask(s,7,place,turn,0x3000,0);tank_solids_apply(s);assert(s->posed==2);
    /* A new heading or place moves the same solid. */
    tank_solids_ask(s,7,place,0,0x3000,0);tank_solids_apply(s);
    assert(s->posed==3 && s->slots[0].handle==handle && stands(&world,&s->shape,0,3,-5,place,0,0x3000,&hit));
    tank_solids_ask(s,7,other,0,0x3000,0);tank_solids_apply(s);
    assert(s->posed==4 && s->slots[0].handle==handle && surfaces(&world)==1);
    assert(stands(&world,&s->shape,1,1,-1,other,0,0x3000,&hit) && !stands(&world,&s->shape,1,1,-1,place,0,0x3000,&hit));
    /* Of two requests for one tank the later counts. */
    tank_solids_ask(s,7,place,0,0,1);tank_solids_ask(s,7,other,turn,0,1);
    assert(s->nasks==1);tank_solids_apply(s);
    assert(s->posed==5 && stands(&world,&s->shape,0,3,-5,other,yaw,0,&hit));
    /* A second tank; the one that stops asking loses its solid and the
       other is left alone. */
    tank_solids_ask(s,7,other,turn,0,1);tank_solids_ask(s,0x10003,place,0,0,1);tank_solids_apply(s);
    assert(s->posed==6 && surfaces(&world)==2);
    tank_solids_ask(s,0x10003,place,0,0,1);tank_solids_apply(s);
    assert(s->posed==6 && surfaces(&world)==1 && !col_contact(&world,handle,&current,&previous));
    assert(stands(&world,&s->shape,0,3,-5,place,0,0,&hit) && !stands(&world,&s->shape,0,3,-5,other,yaw,0,&hit));
    tank_solids_apply(s);assert(!surfaces(&world));
    tank_solids_apply(s);assert(!surfaces(&world) && s->posed==6);
    /* No more solids than there are places for; a place that cannot be a
       surface gives none and is asked again without harm. */
    for(unsigned i=0;i<TANK_SOLID_SLOTS+4;i++){float at[3]={40.f*i,0,0};tank_solids_ask(s,100+i,at,0,0,0);}
    assert(s->nasks==TANK_SOLID_SLOTS);tank_solids_apply(s);
    assert(surfaces(&world)==TANK_SOLID_SLOTS && s->posed==6+TANK_SOLID_SLOTS);
    {float at[3]={40.f*3,0,0};assert(stands(&world,&s->shape,0,3,-5,at,0,0,&hit));}
    /* A full set changes one member. Its replacement must support the
       player on this update, even when the new tank asks first. */
    tank_solids_ask(s,200,other,turn,0,0);
    for(unsigned i=1;i<TANK_SOLID_SLOTS;i++){float at[3]={40.f*i,0,0};tank_solids_ask(s,100+i,at,0,0,0);}
    tank_solids_apply(s);
    assert(surfaces(&world)==TANK_SOLID_SLOTS && s->posed==7+TANK_SOLID_SLOTS);
    assert(stands(&world,&s->shape,0,3,-5,other,yaw,0,&hit));
    tank_solids_apply(s);assert(!surfaces(&world));
    {
        const float nowhere[3]={NAN,0,0};
        tank_solids_ask(s,5,nowhere,0,0,0);tank_solids_apply(s);assert(!surfaces(&world));
        tank_solids_ask(s,5,nowhere,0,0,0);tank_solids_ask(s,6,place,0,0,0);tank_solids_apply(s);
        assert(surfaces(&world)==1 && stands(&world,&s->shape,0,3,-5,place,0,0,&hit));
    }
    /* Freed with a solid standing, the level is left clean. */
    tank_solids_free(s);assert(!surfaces(&world));
    tank_solids_free(NULL);tank_solids_ask(NULL,1,place,0,0,0);tank_solids_apply(NULL);
    free(world.surfaces);
}
/* The prepared shape: every face of it can be met. */
static void prepared(const char *path)
{
    Collision world={0};
    TankSolids *s=tank_solids_load(&world,path);assert(s);
    const TankSolidShape *p=&s->shape;
    assert(p->triangles && p->vertices && p->attribute>0);
    const float place[3]={-40,12,300};const float yaw=1.25f;
    tank_solids_ask(s,1,place,yaw,-0x2345,1);tank_solids_apply(s);
    assert(surfaces(&world)==1);
    const ColTri *made=s->slots[0].triangles;int met=0,flat=0;
    for(int i=0;i<p->triangles;i++) {
        const ColTri *t=made+i;float a[3],b[3],normal[3],u[3],v[3],center[3];
        for(int k=0;k<3;k++){u[k]=t->v[3+k]-t->v[k];v[k]=t->v[6+k]-t->v[k];center[k]=(t->v[k]+t->v[k+3]+t->v[k+6])/3.f;}
        normal[0]=u[1]*v[2]-u[2]*v[1];normal[1]=u[2]*v[0]-u[0]*v[2];normal[2]=u[0]*v[1]-u[1]*v[0];
        float length=sqrtf(normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2]);
        if(length<.001f){flat++;continue;}
        for(int k=0;k<3;k++){normal[k]/=length;a[k]=center[k]+normal[k]*.05f;b[k]=center[k]-normal[k]*.05f;}
        ColHit hit;
        if(!t->mask)continue; /* a face no probe asks for */
        assert(col_probe(&world,a,b,t->mask,&hit) || col_probe(&world,b,a,t->mask,&hit));
        met++;
    }
    printf("prepared tank solid: %d triangles over %d corners, %d met, %d flat, body attribute %d\n",
        p->triangles,p->vertices,met,flat,p->attribute);
    assert(met>=p->triangles*3/4);
    tank_solids_free(s);free(world.surfaces);
}
int main(int argc,char **argv)
{
    reader();pose();solids();
    if(argc>1)prepared(argv[1]);
    puts("tank solid: ok");
    return 0;
}
