#include "movie_shadow.h"
#include "garage_shadow_stream.h"
#include "me_queue.h"
#include "pose_sample.h"
#include "render_dot.h"
#include "source_shadow.h"
#include <string.h>
#ifdef __PSP__
#include <pspkernel.h>
#define MOVIE_PUBLISH(address,bytes) sceKernelDcacheWritebackRange((address),(bytes))
#else
#define MOVIE_PUBLISH(address,bytes) ((void)0)
#endif

/* All 35 film banks fit 72 bones and six shadow actors per segment. The
   original modifier path supports 64 bones in each individual actor. */
enum { MOVIE_SHADOW_BONES=128, MOVIE_SHADOW_ACTORS=16 };
typedef struct {CharPose bind;int parent;uint32_t mesh;} MovieShadowBone;
typedef struct {uint32_t motion;unsigned first,count,frames;} MovieShadowActor;
static struct {
    Scene scene; /* read-only source view, with no pointer to the live Movie */
    MovieShadowBone bones[MOVIE_SHADOW_BONES];
    MovieShadowActor actors[MOVIE_SHADOW_ACTORS];
    float direction[3];unsigned actor_count,bone_count;
} __attribute__((aligned(64))) asset;
static struct {
    float view[16],light[3],frame;unsigned actor,bone;
} __attribute__((aligned(64))) job;
/* ME-private and persistent between bounded chunks. */
static struct {
    float matrix[64][16],input[32][3],camera[32][3];
    unsigned nv,vertex,strips,words;int16_t indices[3072];
} __attribute__((aligned(64))) work;
static unsigned bound_descriptor;
static MovieSource retired_source;

void movie_shadow_publish_source(const MovieSource *source)
{
#ifdef __PSP__
    if(source->image)MOVIE_PUBLISH(source->image,source->length);
    else if(source->paged.pages) {
        unsigned count=(source->length+SCENE_PAGE_SIZE-1)/SCENE_PAGE_SIZE;
        MOVIE_PUBLISH(source->paged.pages,count*sizeof *source->paged.pages);
        for(unsigned i=0;i<count;i++) {
            unsigned bytes=source->length-i*SCENE_PAGE_SIZE;
            MOVIE_PUBLISH(source->paged.pages[i],bytes<SCENE_PAGE_SIZE ? bytes:SCENE_PAGE_SIZE);
        }
    }
#else
    (void)source;
#endif
}
static void free_retired_source(void *storage){movie_source_free(storage);}
void movie_shadow_release(MovieSource *source)
{
    bound_descriptor=0;
    /* Older footage may already be waiting for cancellation. The shared
       slot cannot be lent to the new movie before that callback retires. */
    if(!retired_source.length &&
       garage_shadow_stream_retire(&asset,free_retired_source,&retired_source)) {
        retired_source=*source;memset(source,0,sizeof *source);
    } else movie_source_free(source);
}
static int bind_tree(const Scene *scene,uint32_t node,int parent,const JgcBone *bones,
                     unsigned base,unsigned first,unsigned limit)
{
    while(node) {
        if(asset.bone_count>=limit || !scene_range(scene,node,52))return 0;
        unsigned own=asset.bone_count++,local=own-first;
        if(bones[local].parent!=(parent<0 ? -1:(int)base+parent))return 0;
        MovieShadowBone *b=asset.bones+own;
        CharSampleCursor cursor={.bones=bones};
        chars_sample_prepared(&cursor,local,&b->bind);
        b->mesh=scene_word(scene,node+4);b->parent=parent;
        if(!bind_tree(scene,scene_word(scene,node+44),(int)local,bones,base,first,limit))return 0;
        node=scene_word(scene,node+48);
    }
    return 1;
}
static int bind_segment(const Movie *movie,const Chars *bank)
{
    const Scene *scene=&movie->source;
    asset.scene.image=scene->image;asset.scene.pages=scene->pages;
    asset.scene.base=scene->base;asset.scene.length=scene->length;
    asset.actor_count=asset.bone_count=0;
    for(int i=0;i<movie->model_count;i++) {
        uint32_t actor=movie_actor(movie,i);
        if(scene_word(scene,actor+12)!=8)continue;
        unsigned model=movie->model0+i;
        if(model>=bank->h->n_chars || asset.actor_count>=MOVIE_SHADOW_ACTORS)return 0;
        const JgcChar *ch=bank->chars+model;
        unsigned first=asset.bone_count;
        if(!ch->nbones || ch->nbones>64 || ch->nbones>MOVIE_SHADOW_BONES-first ||
           ch->bone0>bank->h->n_bones || ch->nbones>bank->h->n_bones-ch->bone0 ||
           !bind_tree(scene,scene_word(scene,actor),-1,bank->bones+ch->bone0,ch->bone0,first,first+ch->nbones) ||
           asset.bone_count-first!=ch->nbones)return 0;
        uint32_t motion=scene_word(scene,actor+4);
        MovieShadowActor *target=asset.actors+asset.actor_count++;
        *target=(MovieShadowActor){motion,first,ch->nbones,motion ? scene_word(scene,motion+4):0};
        if(motion && !target->frames)return 0;
    }
    if(!asset.actor_count)return 1;
    uint32_t lights=scene_word(scene,movie->descriptor+4);
    if(!scene_read(scene,scene_word(scene,lights+4),asset.direction,sizeof asset.direction))return 0;
    MOVIE_PUBLISH(&asset,sizeof asset);
    return 1;
}
static int read_mesh(uint32_t mesh)
{
    const Scene *s=&asset.scene;
    if(!scene_range(s,mesh,24))return 0;
    uint32_t vl=scene_word(s,mesh),pl=scene_word(s,mesh+4);
    uint16_t vh[4],ph[3];
    if(!scene_read(s,vl,vh,sizeof vh) || !scene_read(s,pl,ph,sizeof ph))return 0;
    unsigned nv=vh[3];
    if(vh[0]!=34 || vh[2] || !nv || nv>32 || vh[1]!=1+3*nv ||
       ph[0]!=58 || !ph[1] || !ph[2] || ph[2]>64)return 0;
    unsigned words=0,capacity=ph[1]-1;
    if(capacity>sizeof work.indices/sizeof *work.indices ||
       !scene_read(s,pl+6,work.indices,capacity*2) || !scene_read(s,vl+8,work.input,nv*12))return 0;
    for(unsigned k=0;k<ph[2];k++) {
        if(words>=capacity)return 0;
        int len=work.indices[words++];if(len<0)len=-len;
        if(len<3 || (unsigned)len>capacity-words)return 0;
        words+=len;
    }
    work.vertex=0;work.nv=nv;work.words=words;work.strips=ph[2];return 1;
}
static int movie_step_shadow(void *request,GarageShadowSubmit submit,void *context)
{
    (void)request;
    const MovieShadowActor *actor=asset.actors+job.actor;
    const MovieShadowBone *b=asset.bones+actor->first+job.bone;
    if(!work.nv) {
        CharPose pose=b->bind;float local[16];
        /* Modifier actors have flags exactly 8; their motion clamps at the
           final frame. Keep the source cel interpolation and transform order. */
        float frame=job.frame<(float)actor->frames-1 ? job.frame:(float)actor->frames-1;
        if(actor->motion && !scene_sample_njs_nodes(&asset.scene,actor->motion,frame,job.bone,1,actor->count,&pose))return -1;
        chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
        static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        chars_affine_multiply_distinct(work.matrix[job.bone],b->parent>=0 ? work.matrix[b->parent]:identity,local);
        if(b->mesh)return read_mesh(b->mesh) ? 0:-1;
    } else if(work.vertex<work.nv) {
        unsigned end=work.vertex+4;if(end>work.nv)end=work.nv;
        for(;work.vertex<end;work.vertex++) {
            unsigned k=work.vertex;float world[4]={0,0,0,1};
            float point[4]={work.input[k][0],work.input[k][1],work.input[k][2],1};
            for(unsigned r=0;r<3;r++)world[r]=render_dot(work.matrix[job.bone]+r*4,point,4);
            for(unsigned r=0;r<3;r++){
                float value=render_dot(job.view+r*4,world,4);work.camera[k][r]=r ? -value:value;
            }
        }
        return 0;
    } else {
        float volume[64][3];uint16_t indices[3072];
        int count=source_shadow_volume(work.camera,work.nv,work.indices,work.words,work.strips,job.light,500,volume,indices,3072);
        if(count<0)return -1;
        if(count) {
            for(unsigned k=0;k<work.nv*2;k++){volume[k][1]=-volume[k][1];volume[k][2]=-volume[k][2];}
            submit(context,volume,work.nv*2,indices,(unsigned)count);
        }
        work.nv=0;
    }
    if(++job.bone==actor->count){job.bone=0;job.actor++;}
    return job.actor==asset.actor_count;
}
static int movie_shadow_chunk(void *request,GarageShadowSubmit submit,void *context)
{
    /* A reset or cancellation can leave private work half written. First
       chunk starts from the immutable request every time. */
    if(job.actor==UINT32_MAX) {
        job.actor=0;job.bone=0;work.nv=0;
        for(unsigned r=0;r<3;r++){
            float value=render_dot(job.view+r*4,asset.direction,3);job.light[r]=r ? -value:value;
        }
        return 0;
    }
    return movie_step_shadow(request,submit,context);
}
void movie_shadow_frame(const Movie *movie,const Chars *bank,const float view[16])
{
    if((bound_descriptor==movie->descriptor && !asset.actor_count) || !me_shadow_available())return;
    if(!garage_shadow_stream_frame(&asset,movie->descriptor,view,movie->fade<1.f))return;
    if(bound_descriptor!=movie->descriptor) {
        bound_descriptor=movie->descriptor;
        if(!bind_segment(movie,bank))asset.actor_count=0;
        if(!asset.actor_count)return;
    }
    memcpy(job.view,view,sizeof job.view);job.frame=movie->frame;job.actor=UINT32_MAX;
    garage_shadow_stream_submit(&job,sizeof job,movie_shadow_chunk);
}
