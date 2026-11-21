/* Compare source geometry against the old full extrusion, or compare
 * simplified animated geometry before/after actor batching, using
   a 480x272, four-subpixel-bit z-fail rasterizer. Ground, ledges, walls,
   camera intersections, all proxy models and varied light directions. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
static void shadow_test_clear(unsigned);
#include "level_shadow_draw.c"
#include "level_shadow.c"
#include "level_shadow_reference.inc"

#ifndef JGR_SHADOW_SOURCE_PROXY
#define JGR_SHADOW_SOURCE_PROXY 0
#endif
#ifndef JGR_SHADOW_TWELVE_PIECES
#define JGR_SHADOW_TWELVE_PIECES 0
#endif
#ifndef SUB
#define SUB 4
#endif
#define ONE ((int64_t)1<<SUB)
#define W 480
#define H 272
static float scene[H][W];            /* (1-ndc_z)/2 at pixel centre; larger = nearer */
static unsigned char stencil[H][W];
static unsigned char shaded[H][W];
static float projection[16];
static uint64_t raster_fragments,raster_triangles;
static int raster_enabled=1;
static int dry_run; /* count fragments without touching the stencil */

static void shadow_test_clear(unsigned bits)
{if(bits==GU_STENCIL_BUFFER_BIT)memset(stencil,(int)clear_value,sizeof stencil);}
static int stencil_pass(unsigned value)
{
    unsigned a=gu_stencilref&gu_stencilmask,b=value&gu_stencilmask;
    if(gu_stencilfunc==GU_ALWAYS)return 1;
    if(gu_stencilfunc==GU_NOTEQUAL)return a!=b;
    return a==b;
}
static inline void fragment(unsigned x,unsigned y,float z)
{
    if(dry_run){raster_fragments++;return;}
    int pass=stencil_pass(stencil[y][x]);
    int zpass=!gu.enabled[GU_DEPTH_TEST]||z>=scene[y][x];
    int operation=gu_stencilop[!pass?0:!zpass?1:2];unsigned value=stencil[y][x];
    if(operation==GU_INCR)value=value<255?value+1:255;
    else if(operation==GU_DECR)value=value?value-1:0;
    else if(operation==GU_REPLACE)value=gu_stencilref;
    unsigned mask=gu_pixelmask>>24;stencil[y][x]=(unsigned char)((stencil[y][x]&mask)|(value&~mask));
    if(pass&&zpass&&!(gu_pixelmask&0xffffff))shaded[y][x]=1;
    raster_fragments++;
}
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(!raster_enabled)return;
    if(primitive==GU_SPRITES) {
        for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++)fragment(x,y,0);
        return;
    }
    (void)format;
    const float (*v)[3]=vertices;const uint16_t *ix=indices;
    for(int i=0;i<count;i+=3) {
        int64_t X[3],Y[3];double Z[3];
        for(unsigned j=0;j<3;j++) {
            const float *a=v[ix?ix[i+j]:(unsigned)(i+j)];double w=-(double)a[2];
            if(!(w>0)){fprintf(stderr,"vertex behind camera reached the rasteriser\n");abort();}
            double xs=(projection[0]*a[0]/w+1)*W*.5,ys=(1-projection[5]*a[1]/w)*H*.5;
            /* PSP screen coordinates carry four fractional bits and a 4096 range. */
            if(fabs(xs-W*.5)>2040||fabs(ys-H*.5)>2040){fprintf(stderr,"vertex outside GE coordinate range %g %g\n",xs,ys);abort();}
            X[j]=llround(xs*(double)ONE);Y[j]=llround(ys*(double)ONE);
            Z[j]=(1-(projection[10]*a[2]+projection[11])/w)*.5;
        }
        int64_t area=(X[1]-X[0])*(Y[2]-Y[0])-(Y[1]-Y[0])*(X[2]-X[0]);
        if(!area)continue;
        if((area>0)!=(gu.frontface==GU_CW))continue;
        raster_triangles++;
        if(area<0){int64_t t=X[1];X[1]=X[2];X[2]=t;t=Y[1];Y[1]=Y[2];Y[2]=t;double z=Z[1];Z[1]=Z[2];Z[2]=z;area=-area;}
        int64_t minx=X[0],maxx=X[0],miny=Y[0],maxy=Y[0];
        for(unsigned j=1;j<3;j++){if(X[j]<minx)minx=X[j];if(X[j]>maxx)maxx=X[j];if(Y[j]<miny)miny=Y[j];if(Y[j]>maxy)maxy=Y[j];}
        int x0=(int)((minx-ONE/2+ONE-1)>>SUB),x1=(int)((maxx-ONE/2)>>SUB),y0=(int)((miny-ONE/2+ONE-1)>>SUB),y1=(int)((maxy-ONE/2)>>SUB);
        if(x0<0)x0=0;if(y0<0)y0=0;if(x1>W-1)x1=W-1;if(y1>H-1)y1=H-1;
        int64_t bias[3];
        for(unsigned e=0;e<3;e++) {
            unsigned a=e,b=(e+1)%3;int64_t dx=X[b]-X[a],dy=Y[b]-Y[a];
            bias[e]=(dy>0||(dy==0&&dx<0))?0:-1;
        }
        for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++) {
            int64_t px=ONE*x+ONE/2,py=ONE*y+ONE/2;
            int64_t e0=(X[1]-X[0])*(py-Y[0])-(Y[1]-Y[0])*(px-X[0]);
            int64_t e1=(X[2]-X[1])*(py-Y[1])-(Y[2]-Y[1])*(px-X[1]);
            int64_t e2=(X[0]-X[2])*(py-Y[2])-(Y[0]-Y[2])*(px-X[2]);
            if(e0+bias[0]<0||e1+bias[1]<0||e2+bias[2]<0)continue;
            double z=((double)e1*Z[0]+(double)e2*Z[1]+(double)e0*Z[2])/(double)area;
            fragment((unsigned)x,(unsigned)y,(float)z);
        }
    }
}

/* ---- camera helpers copied from the game's conventions ---- */
static void m_identity(float *m){for(int i=0;i<16;i++)m[i]=(i%5==0)?1.f:0.f;}
static void m_mul(float *r,const float *a,const float *b)
{float t[16];for(int i=0;i<4;i++)for(int j=0;j<4;j++){t[i*4+j]=0;for(int k=0;k<4;k++)t[i*4+j]+=a[i*4+k]*b[k*4+j];}memcpy(r,t,sizeof t);}
static void m_perspective(float *m,float fovy,float aspect,float zn,float zf)
{float f=1.0f/tanf(fovy*0.5f);m_identity(m);m[0]=f/aspect;m[5]=f;m[10]=(zf+zn)/(zn-zf);m[11]=2*zf*zn/(zn-zf);m[14]=-1;m[15]=0;}
static void m_lookat(float *m,const float *eye,const float *f,const float *upv)
{
    float s[3]={f[1]*upv[2]-f[2]*upv[1],f[2]*upv[0]-f[0]*upv[2],f[0]*upv[1]-f[1]*upv[0]};float sl=sqrtf(s[0]*s[0]+s[1]*s[1]+s[2]*s[2]);s[0]/=sl;s[1]/=sl;s[2]/=sl;
    float u[3]={s[1]*f[2]-s[2]*f[1],s[2]*f[0]-s[0]*f[2],s[0]*f[1]-s[1]*f[0]};
    m_identity(m);m[0]=s[0];m[1]=s[1];m[2]=s[2];m[3]=-(s[0]*eye[0]+s[1]*eye[1]+s[2]*eye[2]);
    m[4]=u[0];m[5]=u[1];m[6]=u[2];m[7]=-(u[0]*eye[0]+u[1]*eye[1]+u[2]*eye[2]);m[8]=-f[0];m[9]=-f[1];m[10]=-f[2];m[11]=(f[0]*eye[0]+f[1]*eye[1]+f[2]*eye[2]);
}
static void frustum_planes(const float *c,float p[6][4])
{
    for(int i=0;i<4;i++){p[0][i]=c[12+i]+c[i];p[1][i]=c[12+i]-c[i];p[2][i]=c[12+i]+c[4+i];p[3][i]=c[12+i]-c[4+i];p[4][i]=c[12+i]+c[8+i];p[5][i]=c[12+i]-c[8+i];}
    for(int k=0;k<6;k++){float l=sqrtf(p[k][0]*p[k][0]+p[k][1]*p[k][1]+p[k][2]*p[k][2]);for(int i=0;i<4;i++)p[k][i]/=l;}
}

/* ---- analytic receivers: street, a lower terrace beyond a ledge, a wall ---- */
static int scene_kind;
static void build_scene(const float eye[3],const float view[16])
{
    const float *s=view,*u=view+4;float f[3]={-view[8],-view[9],-view[10]};
    for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++) {
        double nx=((x+.5)/W*2-1)/projection[0],ny=(1-(y+.5)/H*2)/projection[5];
        double d[3];for(unsigned k=0;k<3;k++)d[k]=s[k]*nx+u[k]*ny+f[k];
        double best=1e30;
        if(d[1]!=0){double l=(0-eye[1])/d[1];double hx=eye[0]+l*d[0];if(l>0&&(scene_kind==0||hx<=30)&&l<best)best=l;}
        if(scene_kind) {
            if(d[1]!=0){double l=(-80-eye[1])/d[1];double hx=eye[0]+l*d[0];if(l>0&&hx>30&&l<best)best=l;}
            if(d[0]!=0){double l=(30-eye[0])/d[0];double hy=eye[1]+l*d[1];if(l>0&&hy<=0&&hy>=-80&&l<best)best=l;}
            if(d[2]!=0){double l=(-40-eye[2])/d[2];double hy=eye[1]+l*d[1];if(l>0&&hy>=0&&hy<=60&&l<best)best=l;}
        }
        if(best>=1e29||best<=8.)scene[y][x]=best<=8.?1.f:0.f;
        else scene[y][x]=(float)((1-(projection[10]*-best+projection[11])/best)*.5);
    }
}


/* Frozen per-packet front/back order, independent of shipping batching. */
static void baseline_world(void)
{
    if(!packet_count)return;
    sceGuClearStencil(128);sceGuClear(GU_STENCIL_BUFFER_BIT);volume_state(0);
    for(unsigned i=0;i<packet_count;i++) {
        const ShadowPacket *p=packets+i;int format=GU_VERTEX_32BITF|GU_TRANSFORM_3D|(p->ix?GU_INDEX_16BIT:0);
        sceGuFrontFace(GU_CW);sceGuStencilOp(GU_KEEP,GU_INCR,GU_KEEP);
        sceGuDrawArray(GU_TRIANGLES,format,p->count,p->ix,p->v);
        sceGuFrontFace(GU_CCW);sceGuStencilOp(GU_KEEP,GU_DECR,GU_KEEP);
        sceGuDrawArray(GU_TRIANGLES,format,p->count,p->ix,p->v);work.draws+=2;
    }
    resolve(128,255);
}
static void load_motion_bank(Chars *bank,const char *path)
{
    FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
    bank->base=malloc(bytes);assert(bank->base&&fread(bank->base,1,bytes,f)==(size_t)bytes);fclose(f);
    bank->h=(void *)bank->base;assert(!memcmp(bank->h->magic,"JGC2",4)&&bank->h->n_chars>=16);
    bank->chars=(void *)(bank->base+bank->h->off_chars);bank->bones=(void *)(bank->base+bank->h->off_bones);
    bank->motions=(void *)(bank->base+bank->h->off_motions);
}

static ShadowPacketBuilder builder;
static ShadowFramePackets result;
static void worker_capture(void *slot,const float (*vertices)[3],unsigned nv,const uint16_t *indices,unsigned ni)
{
    unsigned group=SHADOW_CITY_MAX_PLACEMENTS+(unsigned)(uintptr_t)slot;
    shadow_packet_source(&builder,&result,1,group,0,vertices,nv,indices,ni);
    while(builder.count && !result.overflow)shadow_packet_step(&builder,&result);
    assert(!result.overflow);
}

/* Fill the shared actor output the same way a player plus four rivals do.
   Include different clips, near-plane crossings and overlapping casters. */
static void cast_five(const LevelShadow *s,const Chars *bank,unsigned trial,
    const float root[16],const float view[16],const float light[3])
{
    shadow_packet_begin(&builder,&result,projection);
    for(unsigned slot=0;slot<SHADOW_FRAME_ACTORS;slot++) {
        unsigned model=(trial+slot)%16;
        const JgcChar *ch=bank->chars+model;
        unsigned motion=(trial/16+slot)%ch->nmotions;
        float frame=(bank->motions[ch->motion0+motion].nframes-1)*((trial%7+.31f)/7.f);
        CharPose pose[64];float matrix[16];
        memcpy(matrix,root,sizeof matrix);
        matrix[3]+=((int)slot-2)*8.f;
        for(unsigned j=0;j<ch->nbones;j++)chars_sample_pose(bank,ch,ch->motion0+motion,frame,j,pose+j);
        int drawn=level_shadow_player(s,bank,model,pose,-1,0,-1,0,0,-1,0,0,
            matrix,view,light,projection,worker_capture,(void *)(uintptr_t)slot);
        assert(drawn>=0);
    }
    for(unsigned i=0;i<result.count;i++)assert(result.range[i].caster>=1&&result.range[i].caster<=SHADOW_FRAME_ACTORS);
}

int main(int argc,char **argv) {
 int animated=argc==4;assert(animated||(argc==3&&JGR_SHADOW_SOURCE_PROXY));
 LevelShadow s;assert(!level_shadow_load(&s,argv[1],argv[2],6));
 JgcHeader header={0};header.n_chars=16;JgcChar models[16]={0};JgcBone bones[1024]={0};Chars bank={.h=&header,.chars=models,.bones=bones};
 for(unsigned m=0;m<16;m++){unsigned first=s.ranges[m][0],n=s.ranges[m][1];models[m].bone0=first;models[m].nbones=n;
  for(unsigned j=0;j<n;j++){int p=s.nodes[first+j].parent;bones[first+j].parent=p<0?-1:(int)first+p;}}
 if(animated)load_motion_bank(&bank,argv[3]);
 m_perspective(projection,2.f*atanf(240.f/536.f),480.f/272.f,8.f,6000.f);
 unsigned cases=0,worst=0,changed=0;uint64_t differences=0,clipped[2]={0},bytes[2]={0};static unsigned char expected[H][W],expected_stencil[H][W];uint64_t draws[2]={0};
 unsigned peak_vertices=0,peak_indices=0,peak_ranges=0;
 for(unsigned trial=0;trial<768;trial++) {
  unsigned model=trial%16;float root[16];m_identity(root);root[7]=(trial/16)%3*45;
  float yaw=trial*.37f,pitch=((int)(trial/3)%7-1)*.12f,dist=trial%9==0?10.f:30.f+trial%4*13.f;
  root[0]=root[10]=cosf(yaw*.61f);root[2]=sinf(yaw*.61f);root[8]=-root[2];
  float fwd[3]={sinf(yaw)*cosf(pitch),-sinf(pitch),-cosf(yaw)*cosf(pitch)},eye[3]={-fwd[0]*dist,root[7]+10-fwd[1]*dist,-fwd[2]*dist};
  float view[16],up[3]={0,1,0};m_lookat(view,eye,fwd,up);
  float light[3]={sinf(trial*.013f),-1,cosf(trial*.013f)};for(unsigned k=0;k<3;k++)light[k]*=.70710678f;
  CharPose pose[64];unsigned first=s.ranges[model][0],n=s.ranges[model][1];
  for(unsigned j=0;j<n;j++){const ShadowPlayerNode *b=s.nodes+first+j;memset(pose+j,0,sizeof *pose);pose[j].keyed=2;
   memcpy(pose[j].pos,b->position,12);memcpy(pose[j].scl,b->scale,12);memcpy(pose[j].ang,b->angle,12);
   for(unsigned k=0;k<3;k++)pose[j].ang[k]+=(int)((trial*977+j*59+k*163)%8192)-4096;}
  if(animated) {
   const JgcChar *ch=bank.chars+model;unsigned motion=(trial/16)%ch->nmotions;
   float frame=(bank.motions[ch->motion0+motion].nframes-1)*((trial%7+.31f)/7.f);
   for(unsigned j=0;j<n;j++)chars_sample_pose(&bank,ch,ch->motion0+motion,frame,j,pose+j);
  }
  scene_kind=trial&1;build_scene(eye,view);
  for(unsigned mode=0;mode<2;mode++) {
   gu_used=0;level_shadow_draw_begin(view,projection);memset(shaded,0,sizeof shaded);raster_enabled=0;
   if(!mode&&!animated)reference_level_shadow_player(&s,&bank,model,pose,-1,0,-1,0,0,-1,0,0,root,view,light,NULL,level_shadow_draw_capture,(void*)1);
   else {
    int packets=mode && animated;
    if(packets)shadow_packet_begin(&builder,&result,projection);
    level_shadow_player(&s,&bank,model,pose,-1,0,-1,0,0,-1,0,0,root,view,light,projection,
                        packets?worker_capture:level_shadow_draw_capture,packets?NULL:(void*)1);
    if(packets)level_shadow_draw_import(&result);
   }
   assert(!work.overflow);clipped[mode]+=work.clipped_triangles;bytes[mode]+=work.bytes;
   raster_enabled=1;if(!mode)baseline_world();else level_shadow_draw_world();draws[mode]+=work.draws;
   if(!mode){memcpy(expected,shaded,sizeof expected);memcpy(expected_stencil,stencil,sizeof stencil);}
   else {unsigned d=0;for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++)d+=shaded[y][x]!=expected[y][x];
    if(d>worst)worst=d;if(d)changed++;differences+=d;if(d>(animated?0u:40u)||(animated&&memcmp(expected_stencil,stencil,sizeof stencil))){fprintf(stderr,"shadow difference trial=%u pixels=%u exact_stencil=%d\n",trial,d,!memcmp(expected_stencil,stencil,sizeof stencil));return 1;}}
  }
  if(animated && (JGR_SHADOW_SOURCE_PROXY || JGR_SHADOW_TWELVE_PIECES)) {
      cast_five(&s,&bank,trial,root,view,light);
      if(result.nv>peak_vertices)peak_vertices=result.nv;
      if(result.ni>peak_indices)peak_indices=result.ni;
      if(result.count>peak_ranges)peak_ranges=result.count;
  }
  cases++;
 }
 if(!animated)assert(clipped[1]<clipped[0]*.75 && bytes[1]<bytes[0]);
 else {
     assert(draws[1]<draws[0]);
     const char *shape=s.proxy?"reduced":"original";
     if(s.proxy && JGR_SHADOW_TWELVE_PIECES)shape="twelve";
     printf("Animated %s batch draws=%llu->%llu\n",
            shape,(unsigned long long)draws[0],(unsigned long long)draws[1]);
     if(JGR_SHADOW_SOURCE_PROXY || JGR_SHADOW_TWELVE_PIECES) {
         assert(peak_vertices>0 && peak_vertices<=SHADOW_FRAME_VERTICES);
         assert(peak_indices>0 && peak_indices<=SHADOW_FRAME_INDICES);
         assert(peak_ranges>0 && peak_ranges<=SHADOW_FRAME_PACKETS);
         printf("Five-caster high water vertices=%u/%u indices=%u/%u ranges=%u/%u\n",
             peak_vertices,SHADOW_FRAME_VERTICES,peak_indices,SHADOW_FRAME_INDICES,peak_ranges,SHADOW_FRAME_PACKETS);
     }
 }
 printf("Player shadow checks passed: frames=%u changed=%u pixels=%llu worst=%u clipped=%llu/%llu bytes=%llu/%llu\n",cases,changed,(unsigned long long)differences,worst,(unsigned long long)clipped[0],(unsigned long long)clipped[1],(unsigned long long)bytes[0],(unsigned long long)bytes[1]);
 if(animated)free(bank.base);level_shadow_free(&s);return 0;
}
