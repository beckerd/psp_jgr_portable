/* Compare the ME's complete output to the existing sky renderer, including
   topology, clipping, interpolated UV/colour and opaque/translucent order. */
#define JGR_SKY_BATCH_REFERENCE 1
#define CHAR_GE_SKINNING 1
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned bytes){(void)p;(void)bytes;}
#include "../src/charanim.c"
#include "../src/sky_me.c"
#include <assert.h>
typedef struct {JgsVert v[3];const void *texture;int textured,cull,face,blend,src,dst;unsigned sf,df;} Triangle;
static Triangle reference[16384];
static unsigned triangles,checking,max_vertices,views;
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(primitive==GU_TRIANGLES && count%3==0 && !gu.enabled[GU_DEPTH_TEST] && gu.depthmask);
    const JgsVert *v=vertices;const unsigned short *idx=indices;
    for(int i=0;i<count;i+=3) {
        assert(triangles<16384);
        Triangle t={.texture=gu.texture,.textured=gu.enabled[GU_TEXTURE_2D],.cull=gu.enabled[GU_CULL_FACE],
            .face=gu.frontface,.blend=gu.enabled[GU_BLEND],.src=gu.src,.dst=gu.dst,.sf=gu.sf,.df=gu.df};
        for(unsigned k=0;k<3;k++)t.v[k]=v[idx ? idx[i+k]:i+k];
        if(checking) {
            const Triangle *r=reference+triangles;
            assert(t.textured==r->textured && t.cull==r->cull && t.blend==r->blend);
            if(t.textured)assert(t.texture==r->texture);
            if(t.cull)assert(t.face==r->face);
            if(t.blend)assert(t.src==r->src && t.dst==r->dst && t.sf==r->sf && t.df==r->df);
            for(unsigned k=0;k<3;k++) {
                assert(t.v[k].color==r->v[k].color);
                const float *a=&t.v[k].x,*b=&r->v[k].x;
                for(unsigned axis=0;axis<3;axis++)assert(fabsf(a[axis]-b[axis])<.003f);
                assert(fabsf(t.v[k].u-r->v[k].u)<1e-5f && fabsf(t.v[k].v-r->v[k].v)<1e-5f);
            }
        } else reference[triangles]=t;
        triangles++;
    }
    (void)format;
}
static void check_view(Chars *c,const int models[3],const float roots[3][16],unsigned count,const float planes[6][4])
{
    checking=triangles=gu_used=0;memset(&gu,0,sizeof gu);chars_frame_begin();
    for(unsigned i=0;i<count;i++)chars_draw_background(c,models[i],roots[i],planes);
    unsigned expected=triangles;chars_frame_end();
    checking=1;triangles=gu_used=0;memset(&gu,0,sizeof gu);chars_frame_begin();
    sky_me_begin(c,models,roots,count,planes);assert(!job.failed);
    if(job.nvertices>max_vertices)max_vertices=job.nvertices;
    assert(sky_me_draw(c,models,roots,count,planes));assert(triangles==expected);
    assert(gu.enabled[GU_DEPTH_TEST] && !gu.depthmask && !gu.enabled[GU_BLEND]);
    assert(gu.enabled[GU_CULL_FACE] && gu.frontface==GU_CW && !gu.enabled[GU_TEXTURE_2D]);
    chars_frame_end();views++;
}
static void synthetic(void)
{
    unsigned char pixels[2048]={0};
    JgcHeader h={.magic="JGC2",.n_chars=1,.n_bones=2,.n_batches=2,.n_verts=6,.n_idx=6,.n_tex=1};
    JgcChar model={.nbones=2};JgcTex texture={.w=32,.h=16,.off_pix=1024};
    JgcBone bones[2]={{.parent=-1,.scl={1,1,1},.nbatch=1},
        {.parent=0,.pos={1,2,3},.ang={1200,3200,6400},.scl={.8f,1.2f,1.5f},.batch0=1,.nbatch=1}};
    JgcBatch batches[2]={{.n_vert=3,.n_idx=3,.flags=4},{.vert_off=3,.idx_off=3,.n_vert=3,.n_idx=3,.flags=19|(4<<5)|(5<<8)}};
    SkinVert vertices[6]={0};unsigned short indices[6]={0,1,2,0,1,2};
    for(unsigned i=0;i<6;i++)vertices[i]=(SkinVert){.u=i*.13f,.v=i*.3f,.color=0xff987654u+i*0x10203,
        .x=(int)(i%3)*3-3,.y=(int)((i+1)%3)*2-3,.z=(i+2)%3,.bone=i/3};
    Chars c={.base=pixels,.h=&h,.chars=&model,.bones=bones,.batch=batches,.tex=&texture,
        .verts=vertices,.idx=indices,.vert_stride=28};
    int models[3]={0};float roots[3][16]={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    for(unsigned axis=0;axis<6;axis++)for(int step=-8;step<9;step++) {
        float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
        planes[axis][3]=step;check_view(&c,models,roots,1,planes);
    }
    /* Invalid distances must not slip through the trivial-accept path. */
    for(unsigned axis=0;axis<6;axis++) {
        float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
        planes[axis][3]=NAN;check_view(&c,models,roots,1,planes);
        planes[axis][3]=INFINITY;check_view(&c,models,roots,1,planes);
    }
    assert(!sky_render_supported(&c,models,0));model.nbones=9;assert(!sky_render_supported(&c,models,1));model.nbones=2;
    c.vert_stride=40;assert(!sky_render_supported(&c,models,1));c.vert_stride=28;
    /* Failure cannot expose an incomplete packet as a valid sky. */
    float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
    sky_me_begin(&c,models,roots,1,planes);job.model=job.phase=job.failed=0;job.nvertices=SKY_ME_OUTPUT_VERTICES;
    while(!sky_render_step(&job)){};assert(job.failed);ticket=0;
    forget_packets(&c);forget_lod(&c);owner=NULL;
}
static void assets(const char *path)
{
    FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
    Chars c={0};c.base=malloc(bytes);assert(c.base && fread(c.base,1,bytes,f)==(size_t)bytes);fclose(f);
    c.h=(void *)c.base;JgcHeader *h=c.h;assert(!memcmp(h->magic,"JGC2",4));
    c.chars=(void *)(c.base+h->off_chars);c.bones=(void *)(c.base+h->off_bones);c.batch=(void *)(c.base+h->off_batches);
    c.verts=c.base+h->off_verts;c.idx=(void *)(c.base+h->off_idx);c.tex=(void *)(c.base+h->off_tex);
    c.motions=(void *)(c.base+h->off_motions);c.vert_stride=28;
    int models[3]={0,1,2};assert(h->n_chars<=3);
    for(unsigned storage=0;storage<3;storage++) {
    if(storage==1) {
        /* The PSP loader may split a bank after heap fragmentation. Every
           immutable alias is published at load, not by each sky request. */
        unsigned offsets[]={h->off_verts,h->off_idx,h->off_motions,h->off_pix,(unsigned)bytes};
        unsigned char **parts[]={&c.vertex_data,&c.index_data,&c.motion_data,&c.texture_data};
        for(unsigned i=0;i<4;i++) {
            unsigned n=offsets[i+1]-offsets[i];*parts[i]=malloc(n ? n:1);assert(*parts[i]);
            memcpy(*parts[i],c.base+offsets[i],n);
        }
        c.verts=c.vertex_data;c.idx=(void *)c.index_data;
        c.tex=(void *)(c.index_data+h->off_tex-h->off_idx);c.motions=(void *)c.motion_data;
    } else if(storage==2) {
        /* Paged banks use a separately allocated batch-to-page directory. */
        c.geometry=calloc(h->n_batches,sizeof *c.geometry);assert(c.geometry);
        for(unsigned i=0;i<h->n_batches;i++) {
            const JgcBatch *b=c.batch+i;
            c.geometry[i]=(CharBatchGeometry){c.vertex_data+b->vert_off*28u,
                (unsigned short *)c.index_data+b->idx_off};
        }
        c.verts=NULL;c.idx=NULL;
    }
    for(unsigned yaw=0;yaw<32;yaw++)for(int pitch=-1;pitch<=1;pitch++)for(unsigned variant=0;variant<3;variant++) {
        float angle=yaw*(6.283185307f/32),tilt=pitch*.65f,co=cosf(angle),si=sinf(angle),cp=cosf(tilt),sp=sinf(tilt);
        float eye[3]={variant==0?0:1200,variant==0?0:75,variant==0?0:-1500};
        float roots[3][16];
        for(unsigned m=0;m<h->n_chars;m++) {
            float a=m==1 ? .35f:0,cosa=cosf(a),sina=sinf(a);
            float root[16]={cosa,0,sina,0,0,1,0,0,-sina,0,cosa,0,0,0,0,1};
            if(variant==1){root[3]=eye[0];root[7]=eye[1];root[11]=eye[2];}memcpy(roots[m],root,64);
        }
        float right[3]={co,0,-si},up[3]={si*sp,cp,co*sp},forward[3]={si*cp,-sp,co*cp};
        float planes[6][4];float fov=variant==2 ? .45f:1.f;
        for(unsigned p=0;p<6;p++) {
            for(unsigned k=0;k<3;k++)planes[p][k]=p<2 ? forward[k]*fov+(p?-1:1)*right[k]:
                p<4 ? forward[k]*(fov*.5667f)+(p==3?-1:1)*up[k]:forward[k]*(p==5?-1:1);
            planes[p][3]=p==4?-1:p==5?20000:0;
            for(unsigned k=0;k<3;k++)planes[p][3]-=planes[p][k]*eye[k];
        }
        check_view(&c,models,roots,h->n_chars,planes);
    }
    forget_packets(&c);forget_lod(&c);owner=NULL;
    }
    free(c.geometry);free(c.vertex_data);free(c.index_data);free(c.motion_data);free(c.texture_data);free(c.base);
}
int main(int argc,char **argv)
{
    synthetic();for(int i=1;i<argc;i++)assets(argv[i]);
    printf("sky render checks passed: %u views, max %u/%u output vertices\n",views,max_vertices,SKY_ME_OUTPUT_VERTICES);return 0;
}
