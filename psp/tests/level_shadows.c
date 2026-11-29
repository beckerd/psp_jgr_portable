/* Small software GE oracle: actual adapter commands, independent ray/box
   expectations, shared alpha/stencil masks, reversed depth and z-fail. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void shadow_test_clear(unsigned);
#include "level_shadow_draw.c"
#include "shadow_receiver_extend.h"
#include "shadow_frame.h"
#include "level_shadow_reference.inc"
#include "shadow_clip_reference.inc"
#include "shadow_clip_checks.inc"
#include "shadow_capture_reference.inc"
#include "shadow_topology.h"
#include "shadow_actor_job.h"
#include "shadow_city_job.h"
#define WIDTH 47
#define HEIGHT 31
static float depth[HEIGHT][WIDTH],colour[HEIGHT][WIDTH];
static unsigned stencil[HEIGHT][WIDTH];
static unsigned clear_value;
static const int full_screen[4]={0,0,480,272};
static int receiver_volume_scissor[4],resolve_scissor[4];
static float projection[16];
static const float identity4[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static const uint16_t cube_indices[36]={0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,3,7,6,3,6,2,0,4,7,0,7,3,1,2,6,1,6,5};
static void shadow_test_clear(unsigned bits)
{
    if(bits!=GU_STENCIL_BUFFER_BIT)return;
    assert(!memcmp(gu_scissor,full_screen,sizeof full_screen));
    for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)stencil[y][x]=clear_value;
}
static int stencil_pass(unsigned value)
{
    unsigned a=gu_stencilref&gu_stencilmask,b=value&gu_stencilmask;
    if(gu_stencilfunc==GU_ALWAYS)return 1;
    if(gu_stencilfunc==GU_NOTEQUAL)return a!=b;
    assert(gu_stencilfunc==GU_EQUAL);return a==b;
}
static void fragment(unsigned x,unsigned y,float z)
{
    int sx=(int)((x+.371f)*480/WIDTH),sy=(int)((y+.429f)*272/HEIGHT);
    if(sx<gu_scissor[0] || sx>=gu_scissor[2] || sy<gu_scissor[1] || sy>=gu_scissor[3])return;
    int pass=stencil_pass(stencil[y][x]);
    int zpass=!gu.enabled[GU_DEPTH_TEST] || (gu_depthfunc==GU_EQUAL ?
        (int)(z*65535.f)==(int)(depth[y][x]*65535.f):z>=depth[y][x]);
    int operation=gu_stencilop[!pass?0:!zpass?1:2];unsigned value=stencil[y][x];
    if(operation==GU_INCR)value=value<255?value+1:255;
    else if(operation==GU_DECR)value=value?value-1:0;
    else if(operation==GU_INVERT)value^=255u;
    else if(operation==GU_REPLACE)value=gu_stencilref;
    else assert(operation==GU_KEEP);
    unsigned mask=gu_pixelmask>>24;stencil[y][x]=(stencil[y][x]&mask)|(value&~mask);
    if(pass&&zpass&&!(gu_pixelmask&0xffffff)) {
        assert(gu.enabled[GU_BLEND]&&gu.src==GU_FIX&&gu.dst==GU_FIX&&gu.sf==0&&gu.df==0x808080);
        colour[y][x]*=128.f/255.f;
    }
}
static float edge(const float a[3],const float b[3],float x,float y)
{return (b[0]-a[0])*(y-a[1])-(b[1]-a[1])*(x-a[0]);}
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(primitive==GU_SPRITES) {
        assert(count==2&&(format&GU_TRANSFORM_2D));
        memcpy(resolve_scissor,gu_scissor,sizeof resolve_scissor);
        for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)fragment(x,y,0);return;
    }
    assert((primitive==GU_TRIANGLES && count%3==0) || (primitive==GU_TRIANGLE_FAN && count>=3));
    if(gu_stencilop[2]==GU_INVERT)assert(!!(format&GU_INDEX_16BIT)==!!indices);
    if(gu_stencilfunc==GU_EQUAL && gu_stencilmask==128)
        memcpy(receiver_volume_scissor,gu_scissor,sizeof receiver_volume_scissor);
    const float (*v)[3]=vertices;const uint16_t *ix=indices;
    int faces=primitive==GU_TRIANGLE_FAN ? count-2:count/3;
    for(int i=0;i<faces;i++) {
        float p[3][3];
        for(unsigned j=0;j<3;j++) {
            unsigned k=primitive==GU_TRIANGLE_FAN ? (j ? i+j:0):3*i+j;
            const float *vertex=v[ix?ix[k]:k];
            const float *view=gu_matrices[GU_VIEW];float a[3];
            for(unsigned k=0;k<3;k++)
                a[k]=view[k]*vertex[0]+view[4+k]*vertex[1]+view[8+k]*vertex[2]+view[12+k];
            float w=-a[2];assert(w>0);
            p[j][0]=(projection[0]*a[0]/w+1)*WIDTH*.5f;
            p[j][1]=(1-projection[5]*a[1]/w)*HEIGHT*.5f;
            p[j][2]=(1-(projection[10]*a[2]+projection[11])/w)*.5f;
            assert(isfinite(p[j][0])&&isfinite(p[j][1])&&isfinite(p[j][2]));
        }
        float area=edge(p[0],p[1],p[2][0],p[2][1]);if(fabsf(area)<1e-7f)continue;
        if(gu.enabled[GU_CULL_FACE] && (area>0)!=(gu.frontface==GU_CW))continue;
        for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
            float a=edge(p[1],p[2],x+.371f,y+.429f)/area;
            float b=edge(p[2],p[0],x+.371f,y+.429f)/area,c=1-a-b;
            if(a>=0&&b>=0&&c>=0)fragment(x,y,a*p[0][2]+b*p[1][2]+c*p[2][2]);
        }
    }
}
static void setup(void)
{
    gu_used=0;memset(&gu,0,sizeof gu);memset(projection,0,sizeof projection);
    sceGuScissor(0,0,480,272);
    projection[0]=projection[5]=1;projection[10]=-11.f/9.f;projection[11]=-20.f/9.f;projection[14]=-1;
    for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
        depth[y][x]=(1-(projection[10]*-6+projection[11])/6)*.5f;colour[y][x]=200;stencil[y][x]=255;
    }
    level_shadow_draw_begin(identity4,projection);
}
static void box(float left,float right,float bottom,float top,float near,float far,void *player)
{
    float v[8][3]={{left,bottom,far},{right,bottom,far},{right,top,far},{left,top,far},
        {left,bottom,near},{right,bottom,near},{right,top,near},{left,top,near}};
    level_shadow_draw_capture(player,v,8,cube_indices,36);
}
static int inside(unsigned x,unsigned y,float left,float right,float bottom,float top)
{
    float px=((x+.371f)/WIDTH*2-1)*6,py=(1-(y+.429f)/HEIGHT*2)*6;
    return px>left&&px<right&&py>bottom&&py<top;
}
static void check_world(float left,float right,float bottom,float top)
{
    level_shadow_draw_world();
    for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
        float expected=inside(x,y,left,right,bottom,top)?200*128.f/255:200;
        if(fabsf(colour[y][x]-expected)>.01f){fprintf(stderr,"pixel %u,%u got %g expected %g stencil=%u\n",x,y,colour[y][x],expected,stencil[y][x]);abort();}
    }
    assert(!gu.enabled[GU_STENCIL_TEST]&&!gu.depthmask&&!gu_pixelmask&&gu_depthfunc==GU_GEQUAL);
}
static void raster(void)
{
    setup();assert(level_shadow_draw_world()==0);
    box(-2,2,-2,2,-4,-8,(void *)1);assert(level_shadow_draw_world()==SHADOW_DRAWN_SKATER);
    setup();box(-2,2,-2,2,-4,-8,0);assert(level_shadow_draw_world()==SHADOW_DRAWN_CITY);
    setup();box(-2,2,-2,2,-4,-8,0);check_world(-2,2,-2,2);
    setup();box(-2,1,-2,2,-4,-8,0);box(-1,2,-2,2,-4,-8,(void *)1);check_world(-2,2,-2,2);
    setup();box(-2,2,-2,2,.5f,-8,0);check_world(-2,2,-2,2); /* near/camera intersection */
    setup();box(-2,2,-2,2,-4,-20,0);check_world(-2,2,-2,2); /* far cap */
    setup();box(-2,2,-2,2,-4,-20,0);box(-2,2,-2,2,-4,-8,0);check_world(-2,2,-2,2); /* far cap winding joins union */
    setup();box(-20,20,-20,20,.5f,-20,0);check_world(-20,20,-20,20); /* camera inside */
    setup();box(-2,2,-2,2,-4,-8,0);check_world(-2,2,-2,2);
    {unsigned before=work.draws;level_shadow_draw_receivers_begin();
     level_shadow_draw_receiver(0);level_shadow_draw_receivers_end();
     assert(work.draws==before && work.world_triangles==24 && !work.receiver_triangles);
     assert(work.stencil_clears==2 && work.resolve_sprites==1); /* no marked actor: no city replay or resolve */
     for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)
        assert(fabsf(colour[y][x]-(inside(x,y,-2,2,-2,2)?200*128.f/255:200))<.01f);}
    setup();box(-2,0,-2,2,-4,-8,0);box(0,2,-2,2,-4,-8,(void *)1);
    assert(level_shadow_draw_world()==(SHADOW_DRAWN_CITY|SHADOW_DRAWN_SKATER));
    level_shadow_draw_receivers_begin();level_shadow_draw_receiver(1);
    for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)if(x%2) {stencil[y][x]=192;colour[y][x]=200;}
    level_shadow_draw_receivers_end();
    assert(work.world_triangles==48 && work.receiver_triangles==24 && work.stencil_clears==2 && work.resolve_sprites==2);
    for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
        int shaded=inside(x,y,-2,x%2?0:2,-2,2);
        assert(fabsf(colour[y][x]-(shaded?200*128.f/255:200))<.01f);
    }
}
static void wall_original(void *context)
{
    static const float test_wall[6][3]={{-3,-2,-6},{3,-2,-6},{3,2,-6},{-3,-2,-6},{3,2,-6},{-3,2,-6}};
    assert(gu_depthfunc==GU_EQUAL && gu.enabled[GU_DEPTH_TEST] && gu.depthmask);
    level_shadow_draw_wall_original_triangles(test_wall,6);
}
static void wall_sections(void *context)
{
    static const float left[4][3]={{-3,-2,-6},{-1,-2,-6},{-1,2,-6},{-3,2,-6}};
    static const float middle[4][3]={{-1,-2,-6},{1,-2,-6},{1,2,-6},{-1,2,-6}};
    static const uint16_t middle_indices[6]={2,3,0,2,0,1};
    static const float right[6][3]={{1,-2,-6},{3,-2,-6},{3,2,-6},{1,-2,-6},{3,2,-6},{1,2,-6}};
    level_shadow_draw_wall_region(left,4,2);
    level_shadow_draw_wall_region_indexed(middle,middle_indices,6,0);
    level_shadow_draw_wall_region_triangles(right,6,-1);
}
static int wall_expected(unsigned x,unsigned y)
{
    if(inside(x,y,-3,-1,-2,2))return 2;
    if(inside(x,y,1,3,-2,2))return -1;
    return 0;
}
typedef struct {unsigned calls;int base_winding;} TestWallPass;
static void wall_pass(void *context,const uint32_t active[SHADOW_CITY_MAX_PLACEMENTS/32])
{
    TestWallPass *pass=context;pass->calls++;
    for(unsigned word=0;word<SHADOW_CITY_MAX_PLACEMENTS/32;word++) {
        unsigned expected=word==2 ? 1u<<4:word==15 ? 1u<<31:0;
        assert(active[word]==expected);
    }
    level_shadow_draw_wall(wall_original,wall_sections,NULL,pass->base_winding,1);
}
static void wall_receiver_replay(void)
{
    /* Every source stencil byte occurs, including both saturation limits.
       Two depth layers (one in front of and one behind the receiver) guard
       against accidentally replacing hidden or completely culled surfaces. */
    const int bases[]={0,2,-1,-3};
    for(unsigned mode=0;mode<4;mode++) {
        int mixed=mode<3;
        setup();volume_state(0);
        for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
            stencil[y][x]=(x+WIDTH*y)&255u;
            depth[y][x]+=(int)(x%3)-1;
        }
        level_shadow_draw_wall(wall_original,wall_sections,NULL,bases[mode],mixed);
        assert(work.draws==(mixed ? 5:1) && work.world_triangles==(mixed ? 10:2));
        for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
            int visible=x%3==1 && inside(x,y,-3,3,-2,2);
            int expected=visible ? 128+(mixed ? wall_expected(x,y):bases[mode]):(int)((x+WIDTH*y)&255u);
            assert(stencil[y][x]==(unsigned)expected && colour[y][x]==200);
        }
    }
    setup();box(-2,2,-1,1,-4,-8,(void *)1);level_shadow_draw_world();
    unsigned actor[HEIGHT][WIDTH];memcpy(actor,stencil,sizeof actor);
    /* Mix the CPU city fallback with retained packets. One owner was
       removed by the current sector mask. Skaters must still affect the
       corrected signed city winding regardless of packet import order. */
    const ShadowFrameRange ranges[]={{.count=3,.sector=2,.placement=511},{.count=3,.sector=3,.placement=510}};
    const float vertices[3][3]={{99,99,-7},{99,100,-7},{100,99,-7}};
    const uint16_t ix[]={0,1,2};
    ShadowFrameDisplay d={.city={.nv=3,.ni=3,.count=2,.range=ranges,.vertices=vertices,.indices=ix},
                          .city_sector_mask={1u<<2},.city_view=identity4};
    for(unsigned mode=1;mode<=2;mode++){
        setup();level_shadow_draw_city_placement(68);
        box(-2,2,-1,1,-4,-8,(void *)1);box(-1,1,-1,1,-4,-8,NULL);
        level_shadow_draw_display(&d);
        TestWallPass pass={.base_winding=bases[mode]};level_shadow_draw_wall_pass(wall_pass,&pass);
        assert(level_shadow_draw_world()==(SHADOW_DRAWN_CITY|SHADOW_DRAWN_SKATER) && pass.calls==1);
        for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
            unsigned expected=actor[y][x]+wall_expected(x,y);
            assert(stencil[y][x]==expected);
            assert(fabsf(colour[y][x]-(expected==128?200:200*128.f/255))<.01f);
        }
        assert(gu_depthfunc==GU_GEQUAL && !gu_pixelmask && !gu.enabled[GU_STENCIL_TEST] && !gu.depthmask);
        setup();box(-1,1,-1,1,-4,-8,NULL);level_shadow_draw_world();assert(pass.calls==1);
    }
}
static void stationary_city_passes(void)
{
    float v[8][3]={{-2,-2,-8},{2,-2,-8},{2,2,-8},{-2,2,-8},
                   {-2,-2,-4},{2,-2,-4},{2,2,-4},{-2,2,-4}};
    uint16_t order[36];memcpy(order,cube_indices,sizeof order);
    ShadowFrameRange range={.count=36};
    ShadowStationaryWindings windings={0};
    ShadowFrameDisplay display={.city={.nv=8,.ni=36,.count=1,.range=&range,.vertices=v,.indices=order},
        .city_sector_mask={1},.city_view=identity4,.city_windings=&windings,.city_order=order};
    setup();level_shadow_draw_native_view(1);level_shadow_draw_display(&display);
    check_world(-2,2,-2,2);
    assert(windings.count==1 && windings.pass[0].valid && work.world_triangles<24);
    /* The unsupported projection leaves the prior lens coefficients in the
       adapter. It must nevertheless draw both full passes with the reordered
       indices, including after the camera starts moving again. */
    setup();projection[8]=.125f;level_shadow_draw_begin(identity4,projection);
    level_shadow_draw_native_view(1);level_shadow_draw_display(&display);
    level_shadow_draw_world();assert(work.world_triangles==24);
    setup();float moved[16];memcpy(moved,identity4,sizeof moved);moved[3]=.1f;
    level_shadow_draw_begin(moved,projection);level_shadow_draw_native_view(1);
    level_shadow_draw_display(&display);level_shadow_draw_world();assert(work.world_triangles==24);
}
static void moving_city_passes(void)
{
    float vertices[16][3];
    uint16_t order[72];
    for(unsigned i=0;i<16;i++) {
        unsigned corner=i%8;
        vertices[i][0]=(corner%4==1 || corner%4==2 ? 2.f:-2.f)+(i>=8 ? 100.f:0.f);
        vertices[i][1]=corner%4>=2 ? 2.f:-2.f;
        vertices[i][2]=corner<4 ? -8.f:-4.f;
    }
    for(unsigned i=0;i<72;i++)order[i]=cube_indices[i%36]+(i>=36?8:0);
    uint16_t exterior[36];memcpy(exterior,order+36,sizeof exterior);
    ShadowFrameRange range={.count=72,.outside={12,12}};
    ShadowStationaryWindings stationary={0};
    ShadowFrameDisplay d={.city={.nv=16,.ni=72,.count=1,.range=&range,.vertices=vertices,.indices=order,
                                 .screen_lens={1,1}},.city_sector_mask={1},.city_view=identity4};
    const float cross[3]={6.f,0,-6.f},far[3]={100.f,0,-6.f};
    assert(!shadow_screen_tiers(cross,d.city.screen_lens) && shadow_screen_tiers(far,d.city.screen_lens)==0x22);
    for(unsigned step=0;step<6;step++) {
        setup();float moved[16];memcpy(moved,identity4,sizeof moved);
        if(step==1){d.city_windings=&stationary;d.city_order=order;}
        if(step==2)moved[3]=.25f;
        if(step==3)moved[3]=-100.f; /* The exterior cube is centered after this cut. */
        if(step==4){moved[0]=moved[10]=cosf(.3f);moved[2]=sinf(.3f);moved[8]=-sinf(.3f);}
        if(step==5)projection[0]=1.2f;
        level_shadow_draw_begin(moved,projection);level_shadow_draw_native_view(1);
        level_shadow_draw_display(&d);level_shadow_draw_world();
        assert(!memcmp(order+36,exterior,sizeof exterior));
        if(step==1)assert(stationary.pass[0].valid && work.world_triangles<24);
        else assert(work.world_triangles==(step<3?24:48));
        if(step==0 || step==3)for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
            float expected=inside(x,y,-2,2,-2,2)?200*128.f/255:200;
            assert(fabsf(colour[y][x]-expected)<.01f);
        }
    }
}
static void expect_matrix(int mode,const float source[16])
{
    for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)
        assert(gu_matrices[mode][4*c+r]==source[4*r+c]);
}
static void replay_restore(void)
{
    const float view[16]={.8f,0,.6f,-3,0,1,0,2,-.6f,0,.8f,-5,0,0,0,1};
    const float vertices[3][3]={{-.2f,0,-5},{.2f,0,-5},{0,.2f,-5}};
    const uint16_t indices[]={0,1,2,2,1,0};
    const ShadowFrameRange range[]={{0,3,0,1},{3,3,1,1}};
    const ShadowPacketView result={3,6,2,1,1,1,0,range,vertices,indices};
    float delta[SHADOW_FRAME_ACTORS][3]={{5,-3,4}};
    for(int marked=0;marked<=1;marked++) {
        setup();matrix(GU_PROJECTION,projection);
        level_shadow_draw_frame(view,projection);
        level_shadow_draw_replay(&result,identity4,delta,~0u);
        level_shadow_draw_world();
        expect_matrix(GU_VIEW,view);expect_matrix(GU_MODEL,identity4);expect_matrix(GU_PROJECTION,projection);
        level_shadow_draw_receivers_begin();level_shadow_draw_receiver(marked);level_shadow_draw_receivers_end();
        expect_matrix(GU_VIEW,view);expect_matrix(GU_MODEL,identity4);expect_matrix(GU_PROJECTION,projection);
    }
}

static void replay_box(float v[8][3],float left,float bottom,float camera_x,float camera_y)
{
    for(unsigned i=0;i<8;i++) {
        v[i][0]=left+camera_x+(i%4==1 || i%4==2 ? 1.25f:0.f);
        v[i][1]=bottom+camera_y+(i%4>=2 ? 1.5f:0.f);
        v[i][2]=i<4 ? -8.f:-4.f;
    }
}

/* Two separated opaque actors receive shadows from the first two city boxes.
   The others cast on the street to their right and below. Packet bounds
   are in the capture camera, while the receiver bounds are in world space. */
static void receiver_scissoring(void)
{
    enum { FULL, BOUNDED, NOT_ENABLED, UNKNOWN_LAST, UNKNOWN_FIRST, EYE_CROSSING, BAD_FLOAT, GE_ONLY, UNBOUNDED_PACKET };
    float view[16],capture_view[16],vertices[32][3];
    float reference_colour[HEIGHT][WIDTH];
    unsigned reference_stencil[HEIGHT][WIDTH];
    const float left[4]={-4,-1,3,-1},bottom[4]={1,1,1,-4};
    memcpy(view,identity4,sizeof view);view[3]=.5f;
    memcpy(capture_view,identity4,sizeof capture_view);capture_view[3]=32;
    uint16_t indices[144];
    ShadowFrameRange ranges[4]={0};
    for(unsigned i=0;i<4;i++) {
        replay_box(vertices+8*i,left[i],bottom[i],capture_view[3],0);
        for(unsigned j=0;j<36;j++)indices[36*i+j]=cube_indices[j]+8*i;
        ranges[i]=(ShadowFrameRange){.first=36*i,.count=36,.pieces=1,
            .box={{left[i]+32,bottom[i],-8},{left[i]+34,bottom[i]+2,-4}}};
    }
    const ShadowPacketView city={.nv=32,.ni=144,.count=4,.city_packets=4,.city_meshes=4,
        .range=ranges,.vertices=vertices,.indices=indices};
    for(unsigned mode=FULL;mode<=UNBOUNDED_PACKET;mode++)for(int defer=0;defer<2;defer++) {
        defer_receiver_bounds=defer;
        if(mode==UNBOUNDED_PACKET)memset(ranges[2].box,0,sizeof ranges[2].box);
        setup();level_shadow_draw_frame(view,projection);
        if(mode!=NOT_ENABLED)level_shadow_draw_native_view(mode!=GE_ONLY);
        level_shadow_draw_replay(&city,capture_view,NULL,1);
        level_shadow_draw_world();
        assert(work.world_triangles==96);
        level_shadow_draw_receivers_begin();
        int transparent_scope=level_shadow_draw_skater_begin();
        level_shadow_draw_receiver(0); /* A transparent-only actor contributes no marker. */
        if(transparent_scope)level_shadow_draw_skater_end(NULL);
        for(unsigned actor=0;actor<2;actor++) {
            float bounds[2][3]={{left[actor]+.1f,1.2f,-6.1f},{left[actor]+1.1f,2.2f,-5.9f}};
            if(mode==EYE_CROSSING && actor==1)bounds[1][2]=1;
            if(mode==BAD_FLOAT && actor==1)bounds[0][0]=NAN;
            int scoped=mode!=FULL && !(mode==UNKNOWN_FIRST && !actor);
            if(scoped)scoped=level_shadow_draw_skater_begin();
            level_shadow_draw_receiver(1);
            unsigned marked=0;
            for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
                if(!inside(x,y,left[actor]+.1f+view[3],left[actor]+1.1f+view[3],1.2f,2.2f))continue;
                stencil[y][x]=192;colour[y][x]=200;marked++;
            }
            assert(marked>0);
            level_shadow_draw_receiver(0);
            if(scoped)level_shadow_draw_skater_end(mode==UNKNOWN_LAST && actor==1?NULL:bounds);
        }
        if(defer)assert(!receiver_region.depth_count);
        if(mode==EYE_CROSSING)assert(receiver_region.unbounded && receiver_region.box_count==(unsigned)defer);
        if(mode==GE_ONLY)assert(!receiver_region.box_count && !receiver_region.boxes);
        /* Material alpha shares stencil storage. The resolve also sees low
           bits written outside all marked actors. */
        stencil[0][WIDTH-1]=63;colour[0][WIDTH-1]=200;
        level_shadow_draw_receivers_end();
        assert(work.stencil_clears==2 && work.resolve_sprites==2);
        assert(!memcmp(gu_scissor,full_screen,sizeof full_screen));
        assert(!memcmp(resolve_scissor,full_screen,sizeof full_screen));
        assert(stencil[0][WIDTH-1]==63 && fabsf(colour[0][WIDTH-1]-200*128.f/255.f)<.01f);
        if(mode==BOUNDED || mode==UNBOUNDED_PACKET) {
            assert(receiver_volume_scissor[0]>0 && receiver_volume_scissor[1]>0);
            assert(receiver_volume_scissor[2]<300 && receiver_volume_scissor[3]<136);
            assert(work.receiver_triangles==(mode==BOUNDED?48:72));
        } else {
            assert(!memcmp(receiver_volume_scissor,full_screen,sizeof full_screen));
            assert(work.receiver_triangles==96);
        }
        if(mode==FULL) {
            for(unsigned actor=0;actor<2;actor++)
                for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)
                    if(inside(x,y,left[actor]+.1f+view[3],left[actor]+1.1f+view[3],1.2f,2.2f))
                        assert(fabsf(colour[y][x]-200*128.f/255.f)<.01f);
            memcpy(reference_colour,colour,sizeof colour);
            memcpy(reference_stencil,stencil,sizeof stencil);
        } else {
            assert(!memcmp(reference_colour,colour,sizeof colour));
            assert(!memcmp(reference_stencil,stencil,sizeof stencil));
        }
    }
}
static int render_receiver_cadence(unsigned frame,int mission,int set,unsigned trial,int marked)
{
    setup();
    /* Deliberately change the camera on every rendered frame. */
    camera[3]=frame*100.f;
    level_shadow_draw_native_view(1);
    level_shadow_draw_receiver_cadence(frame,mission,set,trial);
    int held=mask_reuse;
    box(-2,2,-2,2,-4,-8,0);level_shadow_draw_world();
    level_shadow_draw_receivers_begin();level_shadow_draw_receiver(marked);level_shadow_draw_receivers_end();
    return held;
}
static void receiver_cadence(void)
{
    assert(SHADOW_CITY_REFRESH_FRAMES==3 && SHADOW_RECEIVER_REFRESH_FRAMES==5);
    receiver_history.valid=0;
    for(unsigned i=0;i<22;i++)
        assert(render_receiver_cadence(i,1,0,0,1)==(i%SHADOW_RECEIVER_REFRESH_FRAMES!=0));
    assert(!render_receiver_cadence(22,2,0,0,1)); /* different mission */
    assert(!render_receiver_cadence(23,2,1,0,1)); /* different lesson/set */
    assert(!render_receiver_cadence(24,2,1,1,1)); /* different diagnostic */
    assert(!render_receiver_cadence(26,2,1,1,1)); /* inactive frames */
    assert(render_receiver_cadence(27,2,1,1,0));
    assert(!render_receiver_cadence(28,2,1,1,1)); /* previous frame had no receiver */
}
/* The same published geometry may move on or off the display without a
   new ME job. Test the actor root correction and the projection fallback. */
static void projected_packet_rejection(void)
{
    float vertices[8][3];replay_box(vertices,-1.f,-1.f,0,0);
    ShadowFrameRange range={.count=36,.caster=1,.pieces=1,.box={{-2,-2,-9},{2,2,-3}}};
    ShadowPacketView result={.nv=8,.ni=36,.count=1,.range=&range,
        .vertices=vertices,.indices=cube_indices};
    float delta[SHADOW_FRAME_ACTORS][3]={{25,0,0}};
    setup();level_shadow_draw_replay(&result,identity4,delta,2);level_shadow_draw_world();
    assert(work.offscreen_triangles==12 && !work.world_triangles && work.stencil_clears==1 && !work.resolve_sprites);
    setup();level_shadow_draw_replay(&result,identity4,NULL,2);level_shadow_draw_world();
    assert(!work.offscreen_triangles && work.world_triangles==24 && work.resolve_sprites==1);
    setup();level_shadow_draw_frame(identity4,NULL);level_shadow_draw_replay(&result,identity4,delta,2);
    level_shadow_draw_world();assert(!work.offscreen_triangles && work.world_triangles==24);
    setup();memset(range.box,0,sizeof range.box);level_shadow_draw_replay(&result,identity4,delta,2);
    level_shadow_draw_world();assert(!work.offscreen_triangles && work.world_triangles==24);
}
static void independent_replay_views(void)
{
    float city_vertices[16][3],actor_vertices[16][3];
    uint16_t indices[72];
    for(unsigned i=0;i<72;i++)indices[i]=cube_indices[i%36]+8*(i/36);
    float city_view[16],actor_view[16];
    memcpy(city_view,identity4,sizeof city_view);city_view[3]=2.5f;
    memcpy(actor_view,identity4,sizeof actor_view);actor_view[7]=-1.75f;
    replay_box(city_vertices,-3.f,-1.f,city_view[3],0);
    replay_box(city_vertices+8,-1.5f,-1.f,city_view[3],0);
    replay_box(actor_vertices,0.f,-.75f,0,actor_view[7]);
    replay_box(actor_vertices+8,-.25f,.25f,0,actor_view[7]);
    const ShadowFrameRange city[]={{.first=0,.count=36,.pieces=1,.sector=31},
                                   {.first=36,.count=36,.pieces=1,.sector=63}};
    const ShadowFrameRange actors[]={{.first=0,.count=36,.caster=1,.pieces=1},
                                     {.first=36,.count=36,.caster=2,.pieces=1}};
    ShadowFrameDisplay display={
        .city={16,72,2,2,2,0,0,city,city_vertices,indices},
        .actors={16,72,2,0,0,2,0,actors,actor_vertices,indices},
        .city_view=city_view,.actor_view=actor_view,.caster_mask=7,
        .city_sector_mask={0,1u<<31,0,0},.actor_delta={{0},{2.f,0,0}}};
    for(int show_rival=0;show_rival<=1;show_rival++) {
        setup();
        display.caster_mask=show_rival?7u:3u;
        level_shadow_draw_display(&display);
        level_shadow_draw_world();
        for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++) {
            int marked=inside(x,y,-1.5f,-.25f,-1.f,.5f) ||
                       inside(x,y,0.f,1.25f,-.75f,.75f) ||
                       (show_rival && inside(x,y,1.75f,3.f,.25f,1.75f));
            assert(fabsf(colour[y][x]-(marked ? 200*128.f/255:200))<.01f);
        }
    }
}
static unsigned random_state=0x931da173;
static unsigned random_word(void){random_state=random_state*1664525u+1013904223u;return random_state;}
static float random_float(void){return ((int)(random_word()>>16)-32768)/1024.f;}
static void moving_side_planes(void)
{
    unsigned matches[3]={0};
    for(unsigned i=0;i<10000;i++) {
        float m[16];memcpy(m,identity4,sizeof m);
        float angle=random_float()*.003f,cs=cosf(angle),sn=sinf(angle);
        m[0]=m[10]=cs;m[2]=sn;m[8]=-sn;
        for(unsigned k=0;k<3;k++)m[4*k+3]=random_float();
        float lens[4]={1.2f,1.7f,-1.f,-2.f};
        for(unsigned k=0;k<4;k++)lens[k]=shadow_ge_value(lens[k]);
        unsigned tier=shadow_screen_replay_tier(lens,lens,m);
        matches[tier]++;
        if(!tier)continue;
        for(unsigned t=0;t<16;t++) {
            float v[3]={random_float()*22.f,random_float()*22.f,random_float()*22.f};
            unsigned code=(shadow_screen_tiers(v,lens)>>(tier==1?4:0))&15u;
            const double x=shadow_ge_value(m[0])*v[0]+(double)shadow_ge_value(m[2])*v[2]+shadow_ge_value(m[3]);
            const double y=v[1]+(double)shadow_ge_value(m[7]);
            const double z=shadow_ge_value(m[8])*v[0]+(double)shadow_ge_value(m[10])*v[2]+shadow_ge_value(m[11]);
            double sides[]={-z+lens[0]*x,-z-lens[0]*x,-z+lens[1]*y,-z-lens[1]*y};
            for(unsigned k=0;k<4;k++)if(code&(1u<<k))assert(sides[k]<0);
        }
    }
    assert(matches[0] && matches[1] && matches[2]);
    float m[16],lens[4]={1,1,-1,-2};memcpy(m,identity4,sizeof m);
    m[11]=128;assert(shadow_screen_replay_tier(lens,lens,m)==2);
    m[11]=-128;assert(!shadow_screen_replay_tier(lens,lens,m));
    m[11]=300;assert(!shadow_screen_replay_tier(lens,lens,m));
    m[11]=NAN;assert(!shadow_screen_replay_tier(lens,lens,m));
}

static void topology_equivalence(void)
{
    for(unsigned trial=0;trial<1024;trial++) {
        float v[32][3],a[64][3],b[64][3],light[3];int16_t strips[100];unsigned char faces[80][3];
        unsigned at=0,count=0,n=3+trial%30;
        for(unsigned j=0;j<n;j++)for(unsigned k=0;k<3;k++)v[j][k]=random_float();
        for(unsigned k=0;k<3;k++)light[k]=random_float()/32;
        for(unsigned s=0;s<10;s++) {
            int flip=random_word()&1;strips[at++]=flip?-8:8;
            unsigned start=at;
            for(unsigned j=0;j<8;j++)strips[at++]=random_word()%n;
            for(unsigned j=0;j<6;j++) {
                faces[count][0]=strips[start+j];
                faces[count][1]=strips[start+j+(((j&1)^flip)?2:1)];
                faces[count++][2]=strips[start+j+(((j&1)^flip)?1:2)];
            }
        }
        uint16_t ia[3072],ib[3072];memset(ia,0x9a,sizeof ia);memset(ib,0x9a,sizeof ib);
        unsigned capacity=trial%4?3072:trial%67;float length=trial%3?500.f:.1f;
        int old=source_shadow_volume(v,n,strips,at,10,light,length,a,ia,capacity);
        int fresh=shadow_topology_volume(v,n,faces,count,light,length,b,ib,capacity);
        assert(old==fresh && !memcmp(ia,ib,sizeof ia) && !memcmp(a,b,n*24));
    }
}
static void normal_space_equivalence(void)
{
    const float local[8][3]={{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},
        {-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    unsigned char faces[12][3];float normals[12][3];
    for(unsigned t=0;t<12;t++) {
        float ab[3],bc[3];for(unsigned k=0;k<3;k++)faces[t][k]=cube_indices[t*3+k];
        for(unsigned k=0;k<3;k++){ab[k]=local[faces[t][1]][k]-local[faces[t][0]][k];bc[k]=local[faces[t][2]][k]-local[faces[t][1]][k];}
        for(unsigned k=0;k<3;k++)normals[t][k]=ab[(k+1)%3]*bc[(k+2)%3]-ab[(k+2)%3]*bc[(k+1)%3];
    }
    for(unsigned trial=0;trial<4096;trial++) {
        float m[12],v[8][3],light[3],ll[3],a[16][3],b[16][3];uint16_t ia[128],ib[128];
        /* Includes reflections, nonuniform scale and shear. Near clipping
           is deliberately absent to isolate the cofactor-facing shortcut. */
        for(unsigned k=0;k<12;k++)m[k]=random_float()*.1f;
        m[11]=20.f;for(unsigned k=0;k<3;k++)light[k]=random_float()/32.f;
        for(unsigned i=0;i<8;i++)for(unsigned k=0;k<3;k++)
            v[i][k]=m[k*4]*local[i][0]+m[k*4+1]*local[i][1]+m[k*4+2]*local[i][2]+m[k*4+3];
        for(unsigned k=0;k<3;k++){unsigned x=(k+1)%3,y=(k+2)%3;
            ll[k]=(m[4+x]*m[8+y]-m[8+x]*m[4+y])*light[0]+(m[8+x]*m[y]-m[x]*m[8+y])*light[1]+(m[x]*m[4+y]-m[4+x]*m[y])*light[2];}
        int n=shadow_topology_volume(v,8,faces,12,light,1,a,ia,128);
        int fast=shadow_topology_volume_normals(v,8,faces,normals,12,ll,light,1,b,ib,128);
        assert(n==fast && n>=0 && !memcmp(ia,ib,n*2) && !memcmp(a,b,sizeof a));
    }
}
static void capture_equivalence(void)
{
    unsigned selected=0,chunked=0;float expected[HEIGHT][WIDTH];unsigned expected_stencil[HEIGHT][WIDTH];
    for(unsigned trial=0;trial<128;trial++) {
        float v[256][3];uint16_t ix[1152];unsigned boxes=1+trial%32;
        for(unsigned j=0;j<boxes;j++) {
            float x=trial<32?0:random_float(),y=trial<32?0:random_float();
            float near=-4,far=-8,left=x-2,right=x+2,bottom=y-2,top=y+2;
            if(j==boxes-1){far=-20;if(trial&1)near=.5f;if(trial%5==0){left=-1000;right=1000;bottom=-1000;top=1000;}}
            float cube[8][3]={{left,bottom,far},{right,bottom,far},{right,top,far},{left,top,far},
                {left,bottom,near},{right,bottom,near},{right,top,near},{left,top,near}};
            memcpy(v+j*8,cube,sizeof cube);for(unsigned k=0;k<36;k++)ix[j*36+k]=cube_indices[k]+j*8;
        }
        unsigned old_bytes=0;
        for(unsigned pass=0;pass<2;pass++) {
            setup();
            if(!pass)reference_capture(NULL,v,boxes*8,ix,boxes*36);
            else level_shadow_draw_capture(NULL,v,boxes*8,ix,boxes*36);
            if(!pass)old_bytes=work.bytes;
            else {
                selected+=work.selective_meshes;
                if(work.retained_triangles>256)chunked++;
                if(work.selective_meshes)assert(work.bytes<old_bytes);
            }
            assert(!work.overflow);level_shadow_draw_world();
            if(trial&2) {
                level_shadow_draw_receivers_begin();level_shadow_draw_receiver(1);
                for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)if(x%2){stencil[y][x]=192;colour[y][x]=200;}
                level_shadow_draw_receivers_end();
            }
            if(!pass){memcpy(expected,colour,sizeof colour);memcpy(expected_stencil,stencil,sizeof stencil);}
            else {assert(!memcmp(expected,colour,sizeof colour));assert(!memcmp(expected_stencil,stencil,sizeof stencil));}
        }
    }
    assert(selected && chunked);
}
#include "shadow_batch_checks.inc"
typedef struct {uint64_t hash;unsigned meshes;} GeometryDigest;
static void digest_add(GeometryDigest *d,const void *data,unsigned bytes)
{const unsigned char *p=data;for(unsigned i=0;i<bytes;i++)d->hash=(d->hash^p[i])*UINT64_C(1099511628211);}
static void digest_mesh(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    GeometryDigest *d=context;d->meshes++;digest_add(d,&nv,sizeof nv);digest_add(d,&ni,sizeof ni);
    digest_add(d,v,nv*12);digest_add(d,ix,ni*2);
    /* Exercise the clipper with actual city and animated proxy output,
       using gameplay-scale near/far planes and each generated camera. */
    float p[16]={0};p[0]=.91f;p[5]=1.61f;p[10]=-1508.f/1492.f;p[11]=-24000.f/1492.f;p[14]=-1;
    ShadowClip c;shadow_clip_setup(&c,p);
    for(unsigned i=0;i<ni;i+=3) {
        float triangle[3][3];for(unsigned k=0;k<3;k++)memcpy(triangle[k],v[ix[i+k]],12);
        shadow_clip_check_triangle(&c,triangle);
    }
}
/* Compare the full ordered vertex stream across different ME time slices,
   including when a single model needs several chunks. */
static void city_triangles(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    GeometryDigest *d=context;
    for(unsigned i=0;i<ni;i++){assert(ix[i]<nv);digest_add(d,v[ix[i]],12);}
    d->meshes+=ni/3;
}
static int check_city_sector(void *context,const ShadowCityPlacement *p)
{
    const ShadowCityVisibility *vis=context;
    if(p->sector>=vis->sectors ||
       (vis->restricted && !(vis->mask[p->sector/32]&(1u<<(p->sector%32)))))return 0;
    if(!vis->use_range)return 1;
    float fx=vis->forward_x,fz=vis->forward_z,len=sqrtf(fx*fx+fz*fz);
    if(len>.001f){fx/=len;fz/=len;}
    float dx=p->matrix[3]-vis->eye[0],dy=p->matrix[7]-vis->eye[1],dz=p->matrix[11]-vis->eye[2];
    if(vis->bantam && dx*dx+dy*dy+dz*dz>=400.f*400.f)return 0;
    dx-=fx*vis->ahead;dz-=fz*vis->ahead;
    return dx*dx+dz*dz<vis->radius*vis->radius;
}
static void check_city_steps(const LevelShadow *s,const float view[16],const float planes[6][4],
                             const float eye[3],unsigned trial)
{
    ShadowCityVisibility vis={0};vis.sectors=s->city->sectors;vis.restricted=trial&1;
    for(unsigned i=0;i<4;i++)vis.mask[i]=0xaaaaaaaaU>>((trial>>1)&1);
    vis.use_range=trial&2;vis.bantam=s->city->stage==5;
    memcpy(vis.eye,eye,sizeof vis.eye);
    vis.forward_x=view[8];vis.forward_z=view[10];vis.ahead=70.f;vis.radius=550.f;
    GeometryDigest expected={UINT64_C(1469598103934665603),0},actual=expected;
    level_shadow_city(s,view,planes,check_city_sector,&vis,city_triangles,&expected);
    ShadowCityRotations rotations={0};
    ShadowCityJob job={.rotations=(trial&1) ? &rotations:NULL};int done;
    do {
        unsigned count=actual.meshes,placement=job.placement,index=job.index;
        done=shadow_city_job_step(&job,s,&vis,view,planes,city_triangles,&actual);
        assert(actual.meshes-count<=64 && job.placement<=placement+(actual.meshes==count?8:1));
        for(unsigned i=placement+1;i<job.placement;i++) {
            unsigned sector=s->placements[i].sector;
            assert(vis.restricted && !(vis.mask[sector/32]&(1u<<(sector%32))));
            assert(i!=s->shared_city_first && i!=s->shared_city_second);
        }
        assert(done || job.placement!=placement || job.index>index);
    }while(!done);
    assert(expected.hash==actual.hash && expected.meshes==actual.meshes);
}
/* Direct view accumulation may round differently from world-then-view.
   Compare mesh correspondence and bounded positions, without the retired
   world-space sphere rejection. Raster tests cover actual view rejection. */
static struct {unsigned nv,ni;float v[64][3];uint16_t ix[3072];} player_reference[64];
static unsigned reference_count,comparison_count;
static void save_player(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    (void)context;assert(reference_count<64 && nv<=64 && ni<=3072);
    __typeof__(*player_reference) *p=player_reference+reference_count++;
    p->nv=nv;p->ni=ni;memcpy(p->v,v,nv*12);memcpy(p->ix,ix,ni*2);
}
static void compare_player(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    (void)context;assert(comparison_count<reference_count);
    const __typeof__(*player_reference) *p=player_reference+comparison_count++;
    assert(p->nv==nv);
    /* Edge-on triangles can choose a different silhouette after float
       reassociation. The screen-space reference checks the resulting fill. */
    for(unsigned j=0;j<nv;j++)for(unsigned k=0;k<3;k++)assert(fabsf(p->v[j][k]-v[j][k])<.08f);
    for(unsigned j=0;j<ni;j++)assert(ix[j]<nv);
}
static void geometry_equivalence(const LevelShadow *s)
{
    JgcHeader header={0};header.n_chars=16;JgcChar models[16]={{0}};JgcBone bones[1024]={{0}};
    Chars bank={0};bank.h=&header;bank.chars=models;bank.bones=bones;
    for(unsigned m=0;m<16;m++) {
        unsigned first=s->ranges[m][0],n=s->ranges[m][1];models[m].bone0=first;models[m].nbones=n;
        for(unsigned j=0;j<n;j++){int p=s->nodes[first+j].parent;bones[first+j].parent=p<0?-1:(int)first+p;}
    }
    for(unsigned trial=0;trial<48;trial++) {
        float view[16],root[16],planes[6][4]={{0}},light[3];memcpy(view,identity4,64);memcpy(root,identity4,64);
        float angle=trial*.37f;view[0]=view[10]=cosf(angle);view[2]=sinf(angle);view[8]=-view[2];
        float anchor[3]={0};
        if(s->city->placements){const ShadowCityPlacement *p=s->placements+trial%s->city->placements;for(unsigned k=0;k<3;k++)anchor[k]=p->matrix[k*4+3];}
        for(unsigned k=0;k<3;k++){root[k*4+3]=anchor[k];view[k*4+3]=-(view[k*4]*anchor[0]+view[k*4+1]*anchor[1]+view[k*4+2]*anchor[2]);}
        view[11]-=trial%4?80.f:10000.f;root[7]+=25.f;
        if(trial>=32)view[11]+=trial%4?80.f:10000.f,view[11]+=(int)trial-40;
        for(unsigned i=0;i<6;i++){unsigned k=i/2;float scale=.5f+(i+trial%3)*.25f;
            planes[i][k]=(i&1)?-scale:scale;planes[i][3]=(150.f+trial*17.f)*scale-planes[i][k]*anchor[k];}
        light[0]=sinf(angle);light[1]=-.7f;light[2]=cosf(angle);
        const float (*p)[4]=trial%4?planes:NULL;
        GeometryDigest a={UINT64_C(1469598103934665603),0},b=a;
        assert(level_shadow_city(s,view,p,NULL,NULL,digest_mesh,&a)==reference_level_shadow_city(s,view,p,NULL,NULL,digest_mesh,&b));
        assert(a.hash==b.hash&&a.meshes==b.meshes);
        check_city_steps(s,view,p,anchor,trial);
        for(unsigned m=0;m<16;m++) {
            CharPose pose[64];unsigned first=s->ranges[m][0],n=s->ranges[m][1];
            for(unsigned j=0;j<n;j++) {
                const ShadowPlayerNode *node=s->nodes+first+j;memset(pose+j,0,sizeof *pose);
                pose[j].keyed=trial%8;memcpy(pose[j].pos,node->position,12);memcpy(pose[j].ang,node->angle,12);memcpy(pose[j].scl,node->scale,12);
                pose[j].ang[j%3]+=(int)((trial*977+j*59)%8192)-4096;
                pose[j].pos[j%3]+=(trial%5)-2.f;pose[j].scl[j%3]*=trial&1?1.125f:.875f;
            }
            a=(GeometryDigest){UINT64_C(1469598103934665603),0};b=a;
            reference_count=comparison_count=0;
            int expected=reference_level_shadow_player(s,&bank,m,pose,-1,0,-1,0,0,-1,0,0,root,view,light,NULL,save_player,NULL);
            int actual=level_shadow_player(s,&bank,m,pose,-1,0,-1,0,0,-1,0,0,root,view,light,NULL,compare_player,NULL);
            assert(actual==expected && comparison_count==reference_count);

            /* Frame input owns the keyed channels. Recycle the gameplay
               buffer immediately, as an animation tick may do after launch. */
            ShadowCityHeader city=*s->city;float norm=sqrtf(light[0]*light[0]+light[1]*light[1]+light[2]*light[2]);
            memcpy(city.light,light,sizeof light);LevelShadow scene=*s;scene.city=&city;
            float unit[3]={light[0]/norm,light[1]/norm,light[2]/norm};
            const float *proj=trial%2?projection:NULL;
            ShadowActorInput actor;ShadowActorJob job={0};
            assert(shadow_actor_snapshot(&actor,&scene,&bank,m,pose,root,NULL,0,-1,0,0));
            int drawn=level_shadow_player(&scene,&bank,m,pose,-1,0,-1,0,0,-1,0,0,
                root,view,unit,proj,digest_mesh,&a);
            assert(drawn==(int)a.meshes);
            memset(pose,0,n*sizeof *pose);
            int done=0;unsigned chunks=0;
            while(!done) {
                unsigned before=b.meshes;
                done=shadow_actor_job_step(&job,&scene,&actor,view,proj,0,digest_mesh,&b);
                assert(done>=0 && ++chunks<=1+(n+3)/4+n && b.meshes-before<=1);
            }
            assert(a.hash==b.hash && a.meshes==b.meshes);
        }
    }
}
static unsigned meshes;static float signed_volume,captured_min_x,captured_max_x;
static void captured(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    (void)context;assert(nv&&ni&&!(ni%3));meshes++;
    captured_min_x=captured_max_x=v[0][0];
    for(unsigned i=1;i<nv;i++){captured_min_x=fminf(captured_min_x,v[i][0]);captured_max_x=fmaxf(captured_max_x,v[i][0]);}
    for(unsigned i=0;i<ni;i+=3) {
        assert(ix[i]<nv&&ix[i+1]<nv&&ix[i+2]<nv);
        const float *a=v[ix[i]],*b=v[ix[i+1]],*c=v[ix[i+2]];
        signed_volume+=a[0]*(b[1]*c[2]-b[2]*c[1])+a[1]*(b[2]*c[0]-b[0]*c[2])+a[2]*(b[0]*c[1]-b[1]*c[0]);
    }
}
static void receiver_depth_guards(void)
{
    const int16_t far_box[2][3]={{-10,-10,-304},{10,10,-300}};
    const int16_t crossing_eye[2][3]={{-1,-1,-3},{1,1,2}};
    const float lens[4]={1.f,1.f,-1.0001f,-2.f};
    const float far_plane_lens[4]={1.f,1.f,-1.01f,-2.f};
    ShadowReceiverDepth r[2]={
        {.rect={200,100,280,170},.far_guard=shadow_receiver_far_guard(30,2)},
        {.rect={0,0,20,20},.far_guard=shadow_receiver_far_guard(500,2)}
    };
    /* Raw stencil 192 survives an entire closed shell; the unrelated
       corner receiver stays independent even when its stencil is unknown. */
    r[1].uncertain=1;
    assert(!shadow_receiver_range(r,2,far_box,identity4,lens,1));
    assert(!r[0].uncertain && r[1].uncertain);
    assert(shadow_receiver_range(r,2,far_box,identity4,lens,0) && r[0].uncertain);
    assert(shadow_receiver_range(r,2,far_box,identity4,lens,1));
    r[0].uncertain=0;
    assert(shadow_receiver_range(r,2,crossing_eye,identity4,lens,1) && r[0].uncertain);
    r[0].uncertain=0;
    assert(shadow_receiver_range(r,2,far_box,identity4,far_plane_lens,1) && r[0].uncertain);
    r[0].uncertain=r[1].uncertain=0;
    assert(shadow_receiver_range(r,2,NULL,identity4,lens,1) && r[0].uncertain && r[1].uncertain);
    r[0].uncertain=0;r[0].far_guard=shadow_receiver_far_guard(295,2);
    assert(shadow_receiver_range(r,1,far_box,identity4,lens,1) && r[0].uncertain);
}

static void check_deferred_city(const LevelShadow *runtime,const char *city,const char *players,unsigned stage)
{
    LevelShadow authored;
    assert(!level_shadow_load_reference(&authored,city,players,stage,0));
    assert(!authored.city_prepared && authored.city->size==runtime->city->size);
    FILE *file=fopen(city,"rb");assert(file);
    for(unsigned i=0;i<authored.city->size;i++)assert(fgetc(file)==authored.city_image[i]);
    assert(fgetc(file)==EOF);fclose(file);
    level_shadow_finish_city(&authored);
    const ShadowCityPrepared *prepared=authored.city_prepared;
    level_shadow_finish_city(&authored);
    assert(authored.city_prepared==prepared && !memcmp(authored.city_image,runtime->city_image,authored.city->size));
    level_shadow_free(&authored);
}
static void receiver_mask_distances(void)
{
    static uint16_t mask[MASK_HEIGHT][MASK_STRIDE] __attribute__((aligned(64)));
    const int seeds[][3]={
        {0,0,MASK_SHADED},{MASK_WIDTH-1,MASK_HEIGHT-1,MASK_SHADED},
        {7,9,MASK_LIT},{9,9,MASK_SHADED},{66,60,MASK_SHADED},
        {42,60,MASK_LIT},{123,0,MASK_LIT},{128,MASK_HEIGHT-1,MASK_SHADED}
    };
    unsigned count=sizeof seeds/sizeof *seeds;
    for(unsigned y=0;y<MASK_HEIGHT;y++)for(unsigned x=0;x<MASK_STRIDE;x++)
        mask[y][x]=x<MASK_WIDTH ? MASK_UNKNOWN:0x7afe;
    for(unsigned i=0;i<count;i++)mask[seeds[i][1]][seeds[i][0]]=seeds[i][2];
    extend_receiver_lighting(mask);
    for(int y=0;y<MASK_HEIGHT;y++)for(int x=0;x<MASK_STRIDE;x++) {
        if(x>=MASK_WIDTH){assert(mask[y][x]==0x7afe);continue;}
        unsigned expected=MASK_UNKNOWN;
        for(unsigned i=0;i<count;i++) {
            unsigned distance=abs(x-seeds[i][0])+abs(y-seeds[i][1]);
            unsigned code=2*distance+seeds[i][2];
            if(code<expected)expected=code;
        }
        assert(mask[y][x]==expected);
    }
}

int main(int argc,char **argv)
{
    if(argc==5 && !strcmp(argv[1],"--prepared-city")) {
        LevelShadow bank={0};
        unsigned stage=atoi(argv[4]);
        assert(!level_shadow_load_for_wall_bake(&bank,argv[2],argv[3],stage));
        assert(!!bank.city_lods==!!bank.city->models);
        level_shadow_finish_city(&bank);
        for(unsigned i=0;i<bank.city->placements;i++) {
            const ShadowCityPlacement *p=bank.placements+i;
            float view[16];memcpy(view,identity4,sizeof view);
            float eye[3]={p->matrix[3],p->matrix[7]+20.f,p->matrix[11]+120.f};
            for(unsigned k=0;k<3;k++)view[k*4+3]=-eye[k];
            check_city_steps(&bank,view,NULL,eye,i);
        }
        level_shadow_free(&bank);
        return 0;
    }
    if(argc==5 && (!strcmp(argv[1],"--proxy-bytes") || !strcmp(argv[1],"--city-bytes"))) {
        LevelShadow s;
        if(level_shadow_load_reference(&s,argv[2],argv[3],atoi(argv[4]),1))return 1;
        const LevelShadowProxy *p=s.proxy;
        if(!strcmp(argv[1],"--city-bytes")) {
            check_deferred_city(&s,argv[2],argv[3],atoi(argv[4]));
            fwrite(s.city_image,1,s.city->size,stdout);
        }
        else if(p) {
            fwrite(p->count,1,sizeof p->count,stdout);
            fwrite(p->pieces,sizeof *p->pieces,SHADOW_PLAYER_MODELS*p->stride,stdout);
            fwrite(p->vertex,sizeof *p->vertex,p->vertices,stdout);
            fwrite(p->triangle,sizeof *p->triangle,p->triangles,stdout);
            fwrite(p->normal_bone,sizeof *p->normal_bone,p->triangles,stdout);
            fwrite(p->normal,sizeof *p->normal,p->triangles,stdout);
        }
        level_shadow_free(&s);
        return ferror(stdout)!=0;
    }
    if(argc==5) {LevelShadow s;int r=level_shadow_load_reference(&s,argv[1],argv[2],atoi(argv[3]),1);assert((r==0)==atoi(argv[4]));if(!r)geometry_equivalence(&s);level_shadow_free(&s);return 0;}
    assert(argc==3);raster();wall_receiver_replay();stationary_city_passes();moving_city_passes();moving_side_planes();replay_restore();projected_packet_rejection();independent_replay_views();receiver_scissoring();receiver_depth_guards();receiver_cadence();receiver_mask_distances();topology_equivalence();normal_space_equivalence();capture_equivalence();batch_equivalence();
#if JGR_FPS_SUMMARY && !JGR_SHADOW_COST
    /* Two samples in 64 rendered frames, six clock reads per sample.
       Checkpoints consume counters, not clocks; sampling cadence survives. */
    LevelShadowProfile profile;level_shadow_draw_profile(&profile);
    unsigned clock_before=shadow_test_clock_reads;
    for(unsigned i=0;i<64;i++) {
        setup();box(-2,2,-2,2,-4,-8,0);level_shadow_draw_prepared();level_shadow_draw_world();
        level_shadow_draw_receivers_begin();level_shadow_draw_receiver(i&1);level_shadow_draw_receivers_end();
    }
    level_shadow_draw_profile(&profile);
    assert(profile.frames==64 && profile.timed_frames==2 && profile.actor_skips==32);
    assert(profile.prepare_us==20 && profile.submit_us==40 && shadow_test_clock_reads-clock_before==12);
    level_shadow_draw_profile(&profile);assert(!profile.frames && !profile.timed_frames && !profile.prepare_us);
    assert(shadow_test_clock_reads-clock_before==12);
#else
    assert(!shadow_test_clock_reads); /* Release defaults issue no timing calls. */
#endif
    LevelShadow s;assert(!level_shadow_load_reference(&s,argv[1],argv[2],1,1));
    check_city_steps(&s,identity4,NULL,(const float[3]){0,0,0},0);
    assert(level_shadow_city(&s,identity4,NULL,NULL,NULL,captured,NULL)==1&&meshes==1&&signed_volume>0);
    JgcHeader header={0};header.n_chars=16;JgcChar chars[16]={{0}};JgcBone bones[16]={{0}};Chars bank={0};
    bank.h=&header;bank.chars=chars;bank.bones=bones;chars[0].nbones=1;bones[0].parent=-1;
    CharPose pose={0};pose.keyed=2;pose.pos[0]=999;pose.scl[0]=pose.scl[1]=pose.scl[2]=1;
    float light[3]={0,-1,0};meshes=0;signed_volume=0;
    assert(level_shadow_player(&s,&bank,0,&pose,-1,0,-1,0,0,-1,0,0,identity4,identity4,light,NULL,captured,NULL)==1);
    assert(meshes==1&&signed_volume>0);
    /* Only rotation is keyed: source shadow bind X=2 must survive the
       visible body's deliberately different unkeyed translation X=999. */
    assert(fabsf(captured_min_x-1)<.0001f&&fabsf(captured_max_x-3)<.0001f);
    ShadowActorInput missing;
    assert(!shadow_actor_snapshot(&missing,&s,&bank,0,NULL,identity4,NULL,0,-1,0,0));
    geometry_equivalence(&s);
#if JGR_SHADOW_COST
    /* Exercise actual callback nesting: city/player preparation must pause
       for clipping, which must pause for packet copying, without overlap. */
    for(unsigned frame=0;frame<64;frame++) {
        shadow_cost_begin(frame,1,0,1);setup();
        level_shadow_city(&s,identity4,NULL,NULL,NULL,level_shadow_draw_capture,NULL);
        level_shadow_player(&s,&bank,0,&pose,-1,0,-1,0,0,-1,0,0,identity4,identity4,light,NULL,level_shadow_draw_capture,(void *)1);
        level_shadow_draw_prepared();shadow_cost_prepare_end();level_shadow_draw_world();
        level_shadow_draw_receivers_begin();level_shadow_draw_receiver(1);level_shadow_draw_receivers_end();
    }
    ShadowCostTotal cost;shadow_cost_snapshot(1,1,&cost);
    assert(cost.frames==64 && cost.samples==2 && !cost.errors);
    uint64_t sum=0;for(unsigned i=0;i<SC_WORLD_SUBMIT;i++)sum+=cost.phase_us[i];assert(sum==cost.prepare_us);
    assert(cost.phase_us[SC_CITY_TRANSFORM] && cost.phase_us[SC_PLAYER_TRANSFORM] && cost.phase_us[SC_VOLUME]);
    assert(cost.phase_us[SC_CITY_CLIP] && cost.phase_us[SC_PLAYER_CLIP] && cost.phase_us[SC_CITY_PACKET] && cost.phase_us[SC_PLAYER_PACKET]);
    assert(cost.work[SC_VOLUME_TRIANGLES]==24 && cost.work[SC_CITY_VERTICES]==16 && cost.work[SC_PLAYER_VERTICES]==16);
#endif
    level_shadow_free(&s);puts("level shadow clipping, overlap, receiver masks, assets and proxy checks passed");return 0;
}
