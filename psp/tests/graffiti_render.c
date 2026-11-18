/* Compare production paint submissions to independently filtered source
   triangles. Only zero-alpha standard-blend primitives may disappear. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define JGR_TEST_GUM_MODEL
#include "charpose.h"
static void sceKernelDcacheWritebackRange(const void *p,unsigned bytes){(void)p;(void)bytes;}
static int fail_cache_alloc;
static void *cache_alloc(size_t bytes){return fail_cache_alloc ? NULL:malloc(bytes);}
#define WALL_CACHE_ALLOC cache_alloc
static unsigned pose_calls;
void chars_mesh_matrices(const Chars *c,const JgcChar *ch,int motion,float frame,
                         const float root[16],float mats[64][16])
{
    (void)motion;(void)frame;pose_calls++;
    for(unsigned i=0;i<ch->nbones;i++) {
        const JgcBone *b=c->bones+ch->bone0+i;float local[16];
        chars_local_matrix(local,b->ev,b->pos,b->ang,b->scl);
        chars_affine_multiply(mats[i],b->parent>=0 ? mats[b->parent-ch->bone0]:root,local);
    }
}
void chars_pose_mesh_matrices(const Chars *c,const JgcChar *ch,const CharPose *p,
                              const float root[16],float mats[64][16])
{
    pose_calls++;
    for(unsigned i=0;i<ch->nbones;i++) {
        float local[16];chars_local_matrix(local,p[i].ev,p[i].pos,p[i].ang,p[i].scl);
        const JgcBone *b=c->bones+ch->bone0+i;
        chars_affine_multiply(mats[i],b->parent>=0 ? mats[b->parent-ch->bone0]:root,local);
    }
}
#include "../src/citytags_draw.c"
#include "../src/citytags.c"
#include "../src/object_graffiti_draw.c"
#include "../src/finaltags_draw.c"
static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static uint64_t expected_hash,actual_hash;
static unsigned expected_vertices,actual_vertices,draws,cases;
static void hash_bytes(uint64_t *h,const void *p,size_t n)
{const unsigned char *b=p;for(size_t i=0;i<n;i++){*h^=b[i];*h*=1099511628211ull;}}
static void hash_vertex(uint64_t *h,const CityTagVertex *v,const void *image,unsigned w,unsigned height,
                        int blend,int src,int dst,unsigned sf,unsigned df,int depthmask,int cull)
{
    hash_bytes(h,v,sizeof *v);uintptr_t address=(uintptr_t)image;hash_bytes(h,&address,sizeof address);
    const unsigned state[]={w,height,(unsigned)blend,(unsigned)src,(unsigned)dst,sf,df,(unsigned)depthmask,(unsigned)cull};
    hash_bytes(h,state,sizeof state);
}
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(!memcmp(gu_matrices[GU_MODEL],identity,sizeof identity));
    assert(primitive==GU_TRIANGLES && !indices && count>0 && count<=65535 && count%3==0);
    assert(format==(GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_TRANSFORM_3D));
    assert(gu.enabled[GU_DEPTH_TEST] && !gu.enabled[GU_ALPHA_TEST] && gu_depthoffset==GE_DECAL_DEPTH_BIAS);
    assert(gu.texmode==GU_PSM_4444 && gu.enabled[GU_TEXTURE_2D]);
    assert(gu.wrap_u==GU_CLAMP && gu.wrap_v==GU_CLAMP);
    const CityTagVertex *v=vertices;draws++;
    for(int i=0;i<count;i++)hash_vertex(&actual_hash,v+i,gu.texture,gu.texwidth,gu.texheight,
        gu.enabled[GU_BLEND],gu.enabled[GU_BLEND]?gu.src:0,gu.enabled[GU_BLEND]?gu.dst:0,
        gu.enabled[GU_BLEND]?gu.sf:0,gu.enabled[GU_BLEND]?gu.df:0,gu.depthmask,gu.enabled[GU_CULL_FACE]);
    actual_vertices+=(unsigned)count;
}
static void reset(void)
{
    const float previous_model[16]={1,0,0,32,0,1,0,-16,0,0,1,8,0,0,0,1};
    ge_submit_model(previous_model);
    sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();
    expected_hash=actual_hash=1469598103934665603ull;expected_vertices=actual_vertices=draws=0;
    gu_used=0;test_tex_images=test_blend_funcs=0;
}
static void check(void)
{
    assert(expected_vertices==actual_vertices && expected_hash==actual_hash);
    if(draws)assert(gu_depthoffset==0 && gu.depthmask==GU_FALSE && !gu.enabled[GU_BLEND] && !gu.enabled[GU_TEXTURE_2D]);
    cases++;
}
/* This reference uses original gfo_colour, then the actual material's
   resulting blend factors. It never calls the new visibility helpers. */
static void expect_tri(const GfoVertex *src,const GfoProgress *p,int mode,unsigned flags,
                       const unsigned short *image,unsigned width,unsigned height,
                       const float mats[64][16],int double_transform)
{
    CityTagVertex out[3];unsigned alpha=0;
    for(unsigned j=0;j<3;j++) {
        out[j].u=src[j].u;out[j].v=src[j].v;out[j].colour=gfo_colour(p,src[j].reveal,mode);alpha|=out[j].colour>>24;
        if(!mats)memcpy(&out[j].x,src[j].pos,12);
        else if(double_transform)wall_position(mats[src[j].bone],src[j].pos,&out[j].x);
        else for(unsigned a=0;a<3;a++) {
            const float *m=mats[src[j].bone]+a*4,*v=src[j].pos;
            (&out[j].x)[a]=m[0]*v[0]+m[1]*v[1]+m[2]*v[2]+m[3];
        }
    }
    static const int factors[]={GU_FIX,GU_FIX,GU_OTHER_COLOR,GU_ONE_MINUS_OTHER_COLOR,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,GU_DST_ALPHA,GU_ONE_MINUS_DST_ALPHA};
    unsigned s=(flags>>13)&7,d=(flags>>16)&7;int blend=!!(flags&8);
    if(!alpha && blend && factors[s]==GU_SRC_ALPHA && factors[d]==GU_ONE_MINUS_SRC_ALPHA)return;
    for(unsigned j=0;j<3;j++)hash_vertex(&expected_hash,out+j,image,width,height,blend,
        blend?factors[s]:0,blend?factors[d]:0,blend && s==1?0xffffff:0,blend && d==1?0xffffff:0,
        blend?GU_TRUE:GU_FALSE,!(flags&16));
    expected_vertices+=3;
}
static void expected_city_view(const CityTags *tags,const Graffiti *g,const Tex2dSet *staff,const ObjectView *view)
{
    for(unsigned i=0;i<tags->count;i++) {
        const Spot *s=g->spots+i;if(!s->active || s->attached || (!s->started && !s->pretag))continue;
        if(!object_tag_visible(view,s->x,s->y,s->z))continue;
        const GfoTemplate *t=tags->mesh[i];const GfoVertex *v=gfo_vertices(t);const uint32_t *mat=(const void *)(v+t->nvertex);
        GfoProgress p={s->stroke,s->reveal,s->complete,s->started,0};float matrices[64][16];
        if(!tags->worldspace)wall_matrices(t,s,matrices);
        for(unsigned layer=0;layer<2;layer++)for(unsigned j=0;j<t->nvertex;j+=3) {
            unsigned tex=mat[j];if(tex!=1-layer)continue;
            const unsigned widths[]={128,256,256},heights[]={128,128,128};
            unsigned w=tex ? 256:widths[t->kind-1],h=tex ? 256:heights[t->kind-1];
            const unsigned short *image=tex ? tags->mask:tags->art[t->kind-1];
            if(staff){const Tex2d *card=&staff[3-t->kind].t[0];image=card->px;w=card->w;h=card->h;}
            expect_tri(v+j,&p,s->pretag!=0,mat[j+1],image,w,h,tags->worldspace?NULL:matrices,1);
        }
    }
}
static void expected_city(const CityTags *tags,const Graffiti *g,const Tex2dSet *staff)
{expected_city_view(tags,g,staff,NULL);}
static unsigned short images[8];
static void city_assets(const char *path)
{
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long bytes=ftell(f);rewind(f);
    unsigned char *data=malloc(bytes);assert(data && fread(data,1,bytes,f)==(size_t)bytes);fclose(f);
    unsigned count;memcpy(&count,data+4,4);assert(!memcmp(data,"CWT1",4) && count<4096);
    const GfoTemplate **meshes=calloc(count,sizeof *meshes);Spot *spots=calloc(count,sizeof *spots);assert(meshes && spots);
    unsigned at=8,total=0;
    for(unsigned i=0;i<count;i++) {
        unsigned size;memcpy(&size,data+at,4);meshes[i]=(const void *)(data+at+4);at+=size;assert(at<=(unsigned)bytes);
        spots[i].active=1;spots[i].pretag=1;total+=meshes[i]->nvertex/3;
        spots[i].area=meshes[i]->chain;spots[i].idx=meshes[i]->index;spots[i].size=meshes[i]->kind;
        spots[i].source=(SpotSource *)meshes[i]->descriptor;
    }
    assert(at==(unsigned)bytes);Graffiti g={.spots=spots,.n=(int)count};
    /* A failed rebind is transactional. A successful one invalidates the
       cache; release owns it and can safely be called again. */
    CityTags rebound={0};rebound.image=malloc(bytes);assert(rebound.image);memcpy(rebound.image,data,bytes);
    assert(!citytags_bind(&rebound,rebound.image,bytes,&g,meshes[0]->bank));
    citytags_prepare(&rebound,&g);assert(rebound.draw_cache);
    void *cache_before=rebound.draw_cache;const GfoTemplate **mesh_before=rebound.mesh;
    assert(citytags_bind(&rebound,rebound.image,bytes-1,&g,meshes[0]->bank));
    assert(rebound.draw_cache==cache_before && rebound.mesh==mesh_before && rebound.worldspace);
    assert(!citytags_bind(&rebound,rebound.image,bytes,&g,meshes[0]->bank));
    assert(!rebound.draw_cache && !rebound.worldspace);
    rebound.draw_cache=wall_cache_create(&rebound);assert(rebound.draw_cache);
    citytags_free(&rebound);assert(!rebound.draw_cache && !rebound.image);
    citytags_free(&rebound);cases++;
    CityTags tags={.mesh=meshes,.count=count,.image=data,.art={images,images+1,images+2},.mask=images+3};
    citytags_prepare(&tags,&g);
    assert(tags.draw_cache && ((WallCache *)tags.draw_cache)->bytes<=WALL_CACHE_LIMIT);
    for(unsigned mode=0;mode<2;mode++)for(unsigned stroke=0;stroke<=7;stroke++) {
        const unsigned reveals[]={0,1,31,32,63,128,255,288};
        for(unsigned k=0;k<sizeof reveals/sizeof *reveals;k++) {
            for(unsigned i=0;i<count;i++){spots[i].pretag=(int)mode;spots[i].started=1;spots[i].stroke=stroke;spots[i].reveal=reveals[k];spots[i].complete=stroke==7;}
            reset();expected_city(&tags,&g,NULL);unsigned poses=pose_calls;citytags_draw(&tags,&g);check();assert(poses==pose_calls);
            assert(test_blend_funcs<=1);
            if(mode==1 && !stroke && !reveals[k]) {
                assert(test_tex_images<=draws && draws<=6);printf("%s prepaint triangles=%u -> %u draws=%u texture_binds=%u material_binds=%u cache_bytes=%u\n",path,total,actual_vertices/3,draws,test_tex_images,test_blend_funcs,((WallCache *)tags.draw_cache)->bytes);
            }
            /* Unchanged paint must hit without rescanning even while the
               draw is repeated at a new frame/camera. */
            unsigned hits=wall_cache_totals[1],rebuilds=wall_cache_totals[2];
            reset();expected_city(&tags,&g,NULL);citytags_draw(&tags,&g);check();
            assert(wall_cache_totals[1]==hits+count && wall_cache_totals[2]==rebuilds);
        }
    }
    /* Live credits textures and mixed active/attached/not-started owners. */
    Tex2dSet sets[3]={0};
    for(unsigned i=0;i<3;i++){sets[i].t[0].px=images+4+i;sets[i].t[0].w=sets[i].t[0].h=512;sets[i].n=1;}
    for(unsigned i=0;i<count;i++){spots[i].active=i%3!=0;spots[i].attached=i%4==0;spots[i].started=i%5!=0;spots[i].pretag=i%2;spots[i].stroke=i%7;spots[i].reveal=i%256;}
    reset();expected_city(&tags,&g,sets);citytags_draw_staff(&tags,&g,sets);check();
    /* Different camera/owner admission never reuses a prior frame's set. */
    for(unsigned i=0;i<count;i++){spots[i].x=(int)i*80-1500;spots[i].z=i*35;}
    for(unsigned frame=0;frame<6;frame++) {
        ObjectView view={.valid=1,.fx=frame&1 ? -1.f:1.f,.tangent=.8f,.tag_back=20};view.eye[0]=(int)frame*500-1500;
        reset();expected_city_view(&tags,&g,NULL,&view);citytags_draw_view(&tags,&g,&view);check();
    }
    /* Cache unavailability retains exactly the same ordered geometry. */
    free(tags.draw_cache);tags.draw_cache=NULL;fail_cache_alloc=1;citytags_prepare(&tags,&g);fail_cache_alloc=0;assert(!tags.draw_cache);
    reset();expected_city(&tags,&g,NULL);citytags_draw(&tags,&g);check();
    citytags_prepare(&tags,&g);assert(tags.draw_cache);
    reset();expected_city(&tags,&g,NULL);citytags_draw(&tags,&g);check();
    free(tags.draw_cache);free(meshes);free(spots);free(data);
}
static GfoTemplate *synthetic(void)
{
    size_t bytes=sizeof(GfoTemplate)+sizeof(JgcBone)+12*(sizeof(GfoVertex)+4);
    GfoTemplate *t=calloc(1,bytes);assert(t);t->nbones=1;t->nvertex=12;t->kind=1;
    JgcBone *b=(void *)gfo_bones(t);b->parent=-1;b->scl[0]=b->scl[1]=b->scl[2]=1;
    GfoVertex *v=(void *)gfo_vertices(t);
    const unsigned words[12]={0,31,64,1u<<16,1u<<16,1u<<16,25u<<16,25u<<16,25u<<16,0,0,0};
    for(unsigned i=0;i<12;i++){v[i].u=(float)i/13;v[i].v=(float)i/17;v[i].reveal=words[i];v[i].pos[0]=(float)i-3;v[i].pos[1]=i%3;v[i].pos[2]=2;}
    uint32_t *m=(void *)(v+12);for(unsigned j=0;j<12;j+=3){m[j]=j==6;m[j+1]=0x5900a;m[j+2]=0xffffffff;}
    return t;
}
static void synthetic_checks(void)
{
    GfoTemplate *t=synthetic();const GfoVertex *src=gfo_vertices(t);uint32_t *mat=(void *)(src+t->nvertex);
    const GfoTemplate *mesh[1]={t};Spot spot={.active=1,.started=1,.pretag=1};Graffiti g={.spots=&spot,.n=1};
    CityTags tags={.mesh=mesh,.count=1,.worldspace=1,.art={images,images+1,images+2},.mask=images+3};
    for(unsigned blend=0;blend<64;blend++) {
        for(unsigned j=0;j<12;j+=3)mat[j+1]=8u|((blend&7)<<13)|((blend>>3)<<16)|(j==3?16:0);
        tags.draw_cache=wall_cache_create(&tags);assert(tags.draw_cache);
        for(unsigned mode=0;mode<2;mode++)for(unsigned reveal=0;reveal<66;reveal++) {
            spot.pretag=(int)mode;spot.reveal=reveal;reset();expected_city(&tags,&g,NULL);citytags_draw(&tags,&g);check();
        }
        free(tags.draw_cache);tags.draw_cache=NULL;
    }
    /* Opaque zero-colour triangles still write depth and must survive. */
    for(unsigned j=0;j<12;j+=3)mat[j+1]=0;spot.pretag=0;spot.reveal=0;
    reset();expected_city(&tags,&g,NULL);citytags_draw(&tags,&g);check();assert(actual_vertices==12);
    /* Actor paint: no colour means no hierarchy walk, including completed poses. */
    GfoObject o={.handle=1,.tpl=t,.progress={.started=1}};
    for(unsigned reveal=0;reveal<66;reveal++) {
        o.progress.reveal=reveal;reset();float mats[64][16];Chars bank={.bones=(void *)gfo_bones(t)};JgcChar ch={.nbones=1};
        chars_mesh_matrices(&bank,&ch,-1,0,identity,mats);
        for(unsigned j=0;j<12;j+=3)expect_tri(src+j,&o.progress,0,0x59018,images,128,128,mats,0);
        unsigned poses=pose_calls;gfo_draw_actor(&o,images,NULL,0,-1,0,identity);check();
        if(!expected_vertices)assert(pose_calls==poses && !gu_used && !test_tex_images);
    }
    CharPose pose[20]={0};for(unsigned i=0;i<20;i++){pose[i].scl[0]=pose[i].scl[1]=pose[i].scl[2]=1;pose[i].keyed=7;}
    o.progress.reveal=0;reset();unsigned poses=pose_calls;gfo_draw_actor_pose(&o,images,pose,identity);check();assert(pose_calls==poses);
    o.progress.reveal=32;pose[0].pos[0]=7;pose[0].ang[1]=6000;reset();
    {CharPose completed[64];assert(gfo_completed_pose(t,pose,completed));
     float matrices[64][16];Chars bank={.bones=(void *)gfo_bones(t)};JgcChar ch={.nbones=1};
     chars_pose_mesh_matrices(&bank,&ch,completed,identity,matrices);
     for(unsigned j=0;j<12;j+=3)expect_tri(src+j,&o.progress,0,0x59018,images,128,128,matrices,0);}
    gfo_draw_actor_pose(&o,images,pose,identity);check();assert(actual_vertices>0);
    /* Final tags keep dynamic owner transforms and the same layer order. */
    FinalTags final={0};Spot final_spots[5]={0};Graffiti fg={.spots=final_spots,.n=5};FinalTagArt art={.small=images,.large=images+1,.mask=images+2};
    for(unsigned j=0;j<12;j+=3)mat[j+1]=0x5900a;
    for(unsigned i=0;i<5;i++){final.objects[i].tpl=t;final.materials[i]=mat;memcpy(final.objects[i].matrix,identity,64);final.objects[i].matrix[12]=i*30;final_spots[i].active=1;}
    for(unsigned reveal=0;reveal<66;reveal++) {
        reset();for(unsigned i=0;i<5;i++) {
            final_spots[i].reveal=reveal;GfoProgress progress={.reveal=reveal};float matrices[64][16],root[16];memcpy(root,identity,64);root[3]=i*30;
            Chars bank={.bones=(void *)gfo_bones(t)};JgcChar ch={.nbones=1};chars_mesh_matrices(&bank,&ch,-1,0,root,matrices);
            for(unsigned layer=0;layer<2;layer++)for(unsigned j=0;j<12;j+=3)if(mat[j]==1-layer)
                expect_tri(src+j,&progress,1,mat[j+1],mat[j]?art.mask:i<4?art.large:art.small,mat[j]?256:i<4?256:128,mat[j]?256:128,matrices,0);
        }
        finaltags_draw(&final,&fg,&art);check();assert(test_blend_funcs==1);
    }
    free(t);
}
static void batch_boundaries(void)
{
    const unsigned owners[2]={70,20},vertex_counts[2]={12,4095};
    for(unsigned test=0;test<2;test++) {
        unsigned count=owners[test],nv=vertex_counts[test];
        GfoTemplate *t=calloc(1,sizeof *t+sizeof(JgcBone)+nv*(sizeof(GfoVertex)+4));assert(t);
        t->nbones=1;t->nvertex=nv;t->kind=1;
        GfoVertex *v=(void *)gfo_vertices(t);uint32_t *m=(void *)(v+nv);
        for(unsigned i=0;i<nv;i++){v[i].u=(float)i/nv;v[i].pos[0]=i;v[i].reveal=i%32;}
        for(unsigned i=0;i<nv;i+=3){m[i]=0;m[i+1]=0;m[i+2]=0xffffffff;}
        const GfoTemplate **meshes=calloc(count,sizeof *meshes);Spot *spots=calloc(count,sizeof *spots);assert(meshes && spots);
        for(unsigned i=0;i<count;i++){meshes[i]=t;spots[i].active=spots[i].started=1;spots[i].reveal=i;}
        Graffiti g={.spots=spots,.n=(int)count};
        CityTags tags={.mesh=meshes,.count=count,.worldspace=1,.art={images,images+1,images+2},.mask=images+3};
        tags.draw_cache=wall_cache_create(&tags);assert(test ? !tags.draw_cache:!!tags.draw_cache);
        reset();expected_city(&tags,&g,NULL);citytags_draw(&tags,&g);check();
        assert(draws==2 && actual_vertices==count*nv);
        if(!test) {
            /* Rebuilding progress indices cannot overwrite vertices that
               a previous submission may still be reading. */
            size_t bytes=gu_used;void *pending=malloc(bytes);assert(pending);memcpy(pending,gu_memory,bytes);
            for(unsigned i=0;i<count;i++)spots[i].reveal=32;
            reset();gu_used=bytes;expected_city(&tags,&g,NULL);citytags_draw(&tags,&g);check();
            assert(!memcmp(pending,gu_memory,bytes));free(pending);
        }
        free(tags.draw_cache);free(meshes);free(spots);free(t);
    }
}
int main(int argc,char **argv)
{
    synthetic_checks();batch_boundaries();for(int i=1;i<argc;i++)city_assets(argv[i]);
    printf("graffiti render checks passed: %u cases; exact surviving vertices, colours, material state and ordering\n",cases);
    return 0;
}
