#include "level_shadow.h"
#include "render_math.h"
#include "shadow_actor_job.h"
#include "shadow_city_windings.h"
#include "source_shadow.h"
#include "shadow_topology.h"
#include "shadow_cost.h"
#include "portable_assets.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __PSP__
#include <pspiofilemgr.h>
#endif

static unsigned char *shadow_read(const char *path,unsigned *size)
{
    *size=0;
#ifdef __PSP__
    /* PSP newlib divides a large fread into many small Memory Stick reads.
       Keep the bounded allocation and read directly from the resolved file. */
    SceUID fd=sceIoOpen(path,PSP_O_RDONLY,0);
    if(fd<0)return NULL;
    unsigned char *p=NULL;
    SceOff length=sceIoLseek(fd,0,PSP_SEEK_END);
    if(length>=32 && length<=SHADOW_ASSET_MAX_BYTES && sceIoLseek(fd,0,PSP_SEEK_SET)==0) {
        unsigned n=(unsigned)length,at=0;
        p=malloc(n+1);
        while(p && at<n) {
            int got=sceIoRead(fd,p+at,n+1-at);
            if(got<=0 || (unsigned)got>n-at){free(p);p=NULL;break;}
            at+=(unsigned)got;
        }
    }
    if(sceIoClose(fd)<0){free(p);return NULL;}
    if(p)*size=(unsigned)length;
    return p;
#else
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    if(fseek(f,0,SEEK_END)){fclose(f);return NULL;}
    long n=ftell(f);
    if(n<32 || (unsigned long)n>SHADOW_ASSET_MAX_BYTES || fseek(f,0,SEEK_SET)){fclose(f);return NULL;}
    unsigned char *p=malloc(n);
    if(p && fread(p,1,n,f)!=(unsigned)n){free(p);p=NULL;}
    fclose(f);
    if(p)*size=(unsigned)n;
    return p;
#endif
}
static int finite_values(const float *v,unsigned n)
{for(unsigned i=0;i<n;i++)if(!isfinite(v[i]) || fabsf(v[i])>1e7f)return 0;return 1;}

/* Preserve signed strip winding, face order and degenerates. */
static void shadow_decode_node(const LevelShadow *s,const ShadowPlayerNode *node,
                              unsigned char (*faces)[3],float (*normals)[3])
{
    const int16_t *strip=s->strips+node->i0;
    const float (*v)[3]=s->vertices+node->v0;
    for(unsigned i=0;i<node->strips;i++) {
        int count=*strip++,flip=count<0;
        if(flip)count=-count;
        for(int t=0;t<count-2;t++) {
            const int16_t *ix=strip+t;
            unsigned char *face=*faces++;
            float *normal=*normals++;
            face[0]=ix[0];face[1]=ix[((t&1)^flip)?2:1];face[2]=ix[((t&1)^flip)?1:2];
            float ab[3],bc[3];
            for(unsigned k=0;k<3;k++) {
                ab[k]=v[face[1]][k]-v[face[0]][k];
                bc[k]=v[face[2]][k]-v[face[1]][k];
            }
            for(unsigned k=0;k<3;k++)
                normal[k]=ab[(k+1)%3]*bc[(k+2)%3]-ab[(k+2)%3]*bc[(k+1)%3];
        }
        strip+=count;
    }
}

#if !defined(JGR_SHADOW_SOURCE_PROXY) || !JGR_SHADOW_SOURCE_PROXY
#include "shadow_proxy_disk.h"

static LevelShadowProxy *shadow_proxy_alloc(unsigned vertices,unsigned triangles,unsigned stride)
{
    size_t slots=SHADOW_PLAYER_MODELS*stride;
    size_t size=sizeof(LevelShadowProxy)+slots*sizeof(ShadowProxyPiece)+
                vertices*sizeof(ShadowProxyVertex)+triangles*(3+1+3*sizeof(float));
    if(size>SHADOW_PROXY_MAX_BYTES)return NULL;
    LevelShadowProxy *p=malloc(size);
    if(!p)return NULL;
    p->bytes=(unsigned)size;p->vertices=vertices;p->triangles=triangles;p->stride=stride;
    p->vertex=(void *)(p->pieces+slots);
    p->triangle=(void *)(p->vertex+vertices);
    p->normal_bone=(void *)(p->triangle+triangles);
    p->normal=(void *)(p->normal_bone+triangles);
    return p;
}

static int shadow_proxy_valid(const LevelShadow *s,const LevelShadowProxy *p)
{
    unsigned vertex=0,triangle=0;
    for(unsigned model=0;model<SHADOW_PLAYER_MODELS;model++) {
        unsigned first=s->ranges[model][0],bones=s->ranges[model][1];
        if(p->count[model]<8 || p->count[model]>SHADOW_PROXY_PIECES)return 0;
        for(unsigned j=0;j<p->count[model];j++) {
            const ShadowProxyPiece *piece=p->pieces+model*p->stride+j;
            if(piece->vertex!=vertex || piece->triangle!=triangle ||
               piece->nv<4 || piece->nv>SHADOW_PROXY_VERTICES || piece->nv>p->vertices-vertex ||
               piece->nt!=2*piece->nv-4 || piece->nt>p->triangles-triangle)return 0;
            const ShadowProxyVertex *bindings=p->vertex+vertex;
            for(unsigned k=0;k<piece->nv;k++) {
                if(bindings[k].bone>=bones)return 0;
                const ShadowPlayerNode *bone=&s->nodes[first+bindings[k].bone];
                if(bindings[k].vertex<bone->v0 || bindings[k].vertex-bone->v0>=bone->nv)return 0;
            }
            for(unsigned k=0;k<piece->nt;k++) {
                const unsigned char *face=p->triangle[triangle+k];
                if(face[0]>=piece->nv || face[1]>=piece->nv || face[2]>=piece->nv ||
                   face[0]==face[1] || face[1]==face[2] || face[2]==face[0])return 0;
                unsigned bone=bindings[face[0]].bone;
                if(bindings[face[1]].bone!=bone || bindings[face[2]].bone!=bone)bone=SHADOW_PROXY_BRIDGE;
                if(p->normal_bone[triangle+k]!=bone)return 0;
            }
            vertex+=piece->nv;
            triangle+=piece->nt;
        }
    }
    return vertex==p->vertices && triangle==p->triangles &&
           finite_values((const float *)p->normal,3*triangle);
}

static LevelShadowProxy *shadow_proxy_read(FILE *file,const LevelShadow *s)
{
    ShadowProxyDiskHeader header;
    if(fread(&header,1,sizeof header,file)!=sizeof header || memcmp(header.magic,"SPX1",4) ||
       header.vertices>SHADOW_PLAYER_MODELS*SHADOW_PROXY_PIECES*SHADOW_PROXY_VERTICES ||
       header.triangles>SHADOW_PLAYER_MODELS*SHADOW_PROXY_PIECES*SHADOW_PROXY_FACES)return NULL;
    size_t payload=header.vertices*sizeof(ShadowProxyVertex)+header.triangles*(3+1+3*sizeof(float));
    if(header.size!=sizeof header+payload ||
       header.source_hash!=shadow_proxy_source_hash(s->player_image,s->player->size))return NULL;

    LevelShadowProxy *p=shadow_proxy_alloc(header.vertices,header.triangles,SHADOW_PROXY_PIECES);
    if(!p)return NULL;
    memcpy(p->count,header.count,sizeof p->count);
    memcpy(p->pieces,header.pieces,sizeof header.pieces);
    if(fread(p->vertex,1,payload,file)!=payload || fgetc(file)!=EOF || ferror(file) ||
       !shadow_proxy_valid(s,p)) {
        free(p);
        return NULL;
    }
    return p;
}

#if JGR_SHADOW_TWELVE_PIECES
/* SPX1 groups 0/1 cover the torso/head and groups 6–9 the arms. The
   empty right forearm/hand group is omitted from Combo's SPX1 row. */
enum { BAKED_GROUP=64 };
static const unsigned char skater_layout[SHADOW_SKATER_PIECES]={
    BAKED_GROUP+0,BAKED_GROUP+1,2,3,4,5,6,7,
    BAKED_GROUP+6,BAKED_GROUP+7,BAKED_GROUP+8,BAKED_GROUP+9
};
static const unsigned char combo_layout[SHADOW_SKATER_PIECES]={
    BAKED_GROUP+0,BAKED_GROUP+1,2,3,4,5,6,7,
    12,13,BAKED_GROUP+7,BAKED_GROUP+8
};

static LevelShadowProxy *shadow_skater_bank(const LevelShadow *s,const LevelShadowProxy *baked)
{
    /* Size the final bank before copying. Only the selected meshes stay
       resident, and the worker can traverse them in submission order. */
    ShadowProxyPiece table[SHADOW_PLAYER_MODELS][SHADOW_SKATER_PIECES];
    const unsigned char *layout[SHADOW_PLAYER_MODELS];
    unsigned vertices=0,triangles=0;
    for(unsigned model=0;model<SHADOW_PLAYER_MODELS;model++) {
        if(s->ranges[model][1]!=20)return NULL;
        unsigned first=s->ranges[model][0];
        const ShadowPlayerNode *nodes=s->nodes+first;
        int short_arm=!nodes[17].nv && !nodes[18].nv && !nodes[19].nv;
        if(baked->count[model]!=(short_arm?9:10))return NULL;
        layout[model]=short_arm?combo_layout:skater_layout;
        for(unsigned i=0;i<SHADOW_SKATER_PIECES;i++) {
            unsigned id=layout[model][i],nv,nt;
            if(id>=BAKED_GROUP) {
                const ShadowProxyPiece *group=baked->pieces+model*baked->stride+(id-BAKED_GROUP);
                nv=group->nv;nt=group->nt;
            } else {
                nv=nodes[id].nv;nt=s->topology[first+id].count;
                if(!nv || !nt || nt>UINT8_MAX)return NULL;
            }
            table[model][i]=(ShadowProxyPiece){.vertex=vertices,.triangle=triangles,.nv=nv,.nt=nt};
            vertices+=nv;triangles+=nt;
        }
    }

    LevelShadowProxy *result=shadow_proxy_alloc(vertices,triangles,SHADOW_SKATER_PIECES);
    if(!result)return NULL;
    memcpy(result->pieces,table,sizeof table);
    memset(result->count,SHADOW_SKATER_PIECES,sizeof result->count);
    for(unsigned model=0;model<SHADOW_PLAYER_MODELS;model++) {
        const ShadowPlayerNode *nodes=s->nodes+s->ranges[model][0];
        for(unsigned i=0;i<SHADOW_SKATER_PIECES;i++) {
            const ShadowProxyPiece *out=&table[model][i];
            unsigned id=layout[model][i],v=out->vertex,t=out->triangle;
            if(id>=BAKED_GROUP) {
                const ShadowProxyPiece *group=baked->pieces+model*baked->stride+(id-BAKED_GROUP);
                memcpy(result->vertex+v,baked->vertex+group->vertex,out->nv*sizeof *result->vertex);
                memcpy(result->triangle+t,baked->triangle+group->triangle,out->nt*sizeof *result->triangle);
                memcpy(result->normal_bone+t,baked->normal_bone+group->triangle,out->nt);
                memcpy(result->normal+t,baked->normal+group->triangle,out->nt*sizeof *result->normal);
            } else {
                for(unsigned k=0;k<out->nv;k++)
                    result->vertex[v+k]=(ShadowProxyVertex){.vertex=nodes[id].v0+k,.bone=id};
                memset(result->normal_bone+t,id,out->nt);
                shadow_decode_node(s,nodes+id,result->triangle+t,result->normal+t);
            }
        }
    }
    return result;
}
#endif

static int shadow_proxy_load(LevelShadow *s,const char *players)
{
    char path[JGR_PORTABLE_PATH_MAX];
    const char name[]="playershadowproxy.bin";
    const char *slash=strrchr(players,'/');
    size_t dir=slash?(size_t)(slash+1-players):0;
    if(dir+sizeof name>sizeof path)return -1;
    memcpy(path,players,dir);
    memcpy(path+dir,name,sizeof name);
    FILE *file=fopen(path,"rb");
    if(!file)return errno==ENOENT ? 0:-1;
    LevelShadowProxy *baked=shadow_proxy_read(file,s);
    fclose(file);
    if(!baked)return -1;
#if JGR_SHADOW_TWELVE_PIECES
    s->proxy=shadow_skater_bank(s,baked);
    free(baked);
#else
    s->proxy=baked;
#endif
    return s->proxy ? 0:-1;
}

#endif
#include "shadow_city_mesh.inc"

static void prepare_city_placements(LevelShadow *s)
{
    unsigned count=s->city->placements;
    if(!count)return;
    s->city_prepared=calloc(count,sizeof *s->city_prepared);
    if(!s->city_prepared)return;
    unsigned slots=0;
    for(unsigned i=0;i<count;i++) {
        const ShadowCityPlacement *p=s->placements+i;
        const ShadowCityModel *m=s->models+p->model;
        for(unsigned k=0;k<3;k++) {
            const float *row=p->matrix+k*4,*v=m->center;
            s->city_prepared[i].center[k]=row[0]*v[0]+row[1]*v[1]+row[2]*v[2]+row[3];
        }
        if(slots==SHADOW_CITY_ROTATIONS || s->city_prepared[i].rotation_slot || m->nv>SHADOW_CITY_ROTATED_VERTICES)continue;
        /* Instances with exactly the same model and rotation share the
           camera-space linear terms. Keep each instance's own translation. */
        unsigned slot=0;
        for(unsigned j=i+1;j<count;j++) {
            const ShadowCityPlacement *other=s->placements+j;
            if(other->model!=p->model || memcmp(p->matrix,other->matrix,12) ||
               memcmp(p->matrix+4,other->matrix+4,12) || memcmp(p->matrix+8,other->matrix+8,12))continue;
            if(!slot)slot=++slots;
            s->city_prepared[j].rotation_slot=slot;
        }
        s->city_prepared[i].rotation_slot=slot;
    }
}
void level_shadow_free(LevelShadow *s)
{
    free((void *)s->city_lods);
    free(s->proxy);free(s->city_prepared);free(s->city_image);free(s->player_image);
    free(s->topology);free(s->triangles);free(s->normals);memset(s,0,sizeof *s);
}
static int shadow_read_source_banks(LevelShadow *s,const char *city,const char *players,unsigned stage)
{
    memset(s,0,sizeof *s);unsigned size;
    s->city_image=shadow_read(city,&size);if(!s->city_image)goto invalid;
    if(size<48)goto invalid;
    const ShadowCityHeader *h=(const void *)s->city_image;s->city=h;
    if(memcmp(h->magic,"JSH1",4)||h->stage!=stage||stage<1||stage>6||h->size!=size||h->sectors>128||
       h->models>SHADOW_CITY_MAX_MODELS||h->placements>SHADOW_CITY_MAX_PLACEMENTS||h->off_models!=48||
       h->off_placements!=48+h->models*sizeof(ShadowCityModel)||!finite_values(h->light,4)||h->extrusion<=0||h->extrusion>1000)goto invalid;
    if(h->light[0]*h->light[0]+h->light[1]*h->light[1]+h->light[2]*h->light[2]<.0001f)goto invalid;
    unsigned end=h->off_placements+h->placements*sizeof(ShadowCityPlacement);
    if(end>size || (!h->models && (h->placements||h->sectors)) || (h->models && !h->sectors))goto invalid;
    s->models=(const void *)(s->city_image+48);s->placements=(const void *)(s->city_image+h->off_placements);
    for(unsigned i=0;i<h->models;i++) {
        const ShadowCityModel *m=s->models+i;
        if(m->vertices!=end||!m->nv||m->nv>SHADOW_CITY_MAX_VERTICES||!m->ni||m->ni>24576||m->ni%3||
           m->indices!=end+m->nv*12||m->indices>size||m->ni*2>size-m->indices||
           !finite_values(m->center,4)||m->radius<0)goto invalid;
        const float (*v)[3]=(const void *)(s->city_image+m->vertices);
        const uint16_t *ix=(const void *)(s->city_image+m->indices);
        for(unsigned j=0;j<m->nv;j++) {
            if(!finite_values(v[j],3))goto invalid;
            float d=0;for(unsigned k=0;k<3;k++){float e=v[j][k]-m->center[k];d+=e*e;}
            if(d>(m->radius+.01f)*(m->radius+.01f))goto invalid;
        }
        uint32_t used[(SHADOW_CITY_MAX_VERTICES+31)/32]={0};
        unsigned distinct=0;
        for(unsigned j=0;j<m->ni;j++) {
            unsigned v=ix[j];if(v>=m->nv)goto invalid;
            uint32_t bit=1u<<(v%32);
            distinct+=(used[v/32]&bit)==0;used[v/32]|=bit;
        }
        if(distinct==m->nv)s->dense_city_models[i/32]|=1u<<(i%32);
        end=(m->indices+m->ni*2+3)&~3u;if(end>size)goto invalid;
    }
    if(end!=size)goto invalid;
    for(unsigned i=0;i<h->placements;i++) {
        const ShadowCityPlacement *p=s->placements+i;
        if(p->sector>=h->sectors||p->model>=h->models||!finite_values(p->matrix,12))goto invalid;
        /* Placement matrices contain only rotation and translation. Bounding
           spheres rely on this; reject corrupt scale/shear at the boundary. */
        for(unsigned r=0;r<3;r++)for(unsigned c=0;c<3;c++) {
            float d=0;for(unsigned k=0;k<3;k++)d+=p->matrix[r*4+k]*p->matrix[c*4+k];
            if(fabsf(d-(r==c))>.002f)goto invalid;
        }
    }
    /* Shibuya lists the same modifier in two sectors. Keep both original
       stencil operations, including their positions among the other volumes. */
    if(stage==1) {
        const ShadowCityPlacement *first=NULL;
        for(unsigned i=0;i<h->placements;i++) {
            const ShadowCityPlacement *p=s->placements+i;
            if(p->source==0x8cdcc1f4u)first=p;
            if(p->source==0x8cdcc754u && first && p->sector!=first->sector &&
               p->model==first->model && !memcmp(p->matrix,first->matrix,sizeof p->matrix)) {
                s->shared_city_first=(unsigned short)(first-s->placements);
                s->shared_city_second=(unsigned short)i;
                break;
            }
        }
    }
    s->player_image=shadow_read(players,&size);if(!s->player_image)goto invalid;
    const ShadowPlayerHeader *b=(const void *)s->player_image;s->player=b;
    if(memcmp(b->magic,"PSH1",4)||b->size!=size||!b->nodes||b->nodes>1024||b->vertices>32768||b->indices>196608||
       b->off_nodes!=160||b->off_vertices!=160+b->nodes*sizeof(ShadowPlayerNode)||
       b->off_indices!=b->off_vertices+b->vertices*12||b->size!=b->off_indices+b->indices*2)goto invalid;
    s->ranges=(const void *)(s->player_image+32);s->nodes=(const void *)(s->player_image+b->off_nodes);
    s->vertices=(const void *)(s->player_image+b->off_vertices);s->strips=(const void *)(s->player_image+b->off_indices);
    s->topology=calloc(b->nodes,sizeof *s->topology);if(!s->topology)goto invalid;
    unsigned node=0,vertex=0,index=0,triangles=0;
    for(unsigned model=0;model<SHADOW_PLAYER_MODELS;model++) {
        unsigned n=s->ranges[model][1];
        if(s->ranges[model][0]!=node||!n||n>64||n>b->nodes-node)goto invalid;
        for(unsigned j=0;j<n;j++,node++) {
            const ShadowPlayerNode *p=s->nodes+node;
            if(p->parent<-1||p->parent>=(int)j||p->nv>32||p->ni>512||p->strips>64||p->v0!=vertex||p->i0!=index||
               p->nv>b->vertices-vertex||p->ni>b->indices-index||!finite_values(p->position,3)||!finite_values(p->scale,3))goto invalid;
            unsigned at=0;s->topology[node].first=triangles;
            for(unsigned strip=0;strip<p->strips;strip++) {
                if(at>=p->ni)goto invalid;
                int count=s->strips[index+at++];if(count<0)count=-count;
                if(count<3||(unsigned)count>p->ni-at)goto invalid;
                triangles+=(unsigned)count-2;
                for(int k=0;k<count;k++)if((unsigned)s->strips[index+at++]>=p->nv)goto invalid;
            }
            if(at!=p->ni || (!!p->nv != !!p->strips))goto invalid;
            s->topology[node].count=triangles-s->topology[node].first;
            vertex+=p->nv;index+=p->ni;
        }
    }
    if(node!=b->nodes||vertex!=b->vertices||index!=b->indices||!finite_values(&s->vertices[0][0],vertex*3))goto invalid;
#if !defined(JGR_SHADOW_SOURCE_PROXY) || !JGR_SHADOW_SOURCE_PROXY
    if(shadow_proxy_load(s,players))goto invalid;
    if(s->proxy) {
        free(s->topology);
        s->topology=NULL;
        s->topology_bytes=s->proxy->bytes;
        return 0;
    }
#endif
    /* Decode signed strips only once. Three bytes retain every triangle's
       ordered vertices/edges, including duplicate and degenerate faces.
       Active adjacency still depends on this frame's light-facing tests. */
    if(triangles) {
        s->triangles=malloc(triangles*sizeof *s->triangles);if(!s->triangles)goto invalid;
        s->normals=malloc(triangles*sizeof *s->normals);if(!s->normals)goto invalid;
        for(unsigned j=0;j<b->nodes;j++) {
            unsigned first=s->topology[j].first;
            shadow_decode_node(s,s->nodes+j,s->triangles+first,s->normals+first);
        }
    }
    s->topology_bytes=b->nodes*sizeof *s->topology+triangles*(sizeof *s->triangles+sizeof *s->normals);
    return 0;
invalid:level_shadow_free(s);return -1;
}
int level_shadow_load_for_wall_bake(LevelShadow *s,const char *city,const char *players,unsigned stage)
{
    if(shadow_read_source_banks(s,city,players,stage))return -1;
    if(!s->city->models)return 0;
    if(!shadow_city_load_lods(s,city))return 0;
    level_shadow_free(s);
    return -1;
}
void level_shadow_finish_city(LevelShadow *s)
{
    if(!s || !s->city || s->city_finished)return;
    kogane_fence_shadows(s);
    prepare_city_placements(s);
    s->city_finished=1;
}
int level_shadow_load(LevelShadow *s,const char *city,const char *players,unsigned stage)
{
    int result=level_shadow_load_for_wall_bake(s,city,players,stage);
    if(!result)level_shadow_finish_city(s);
    return result;
}
#ifndef __PSP__
/* Host reference comparisons also exercise the unreduced source stream. */
int level_shadow_load_reference(LevelShadow *s,const char *city,const char *players,unsigned stage,int finish)
{
    int result=shadow_read_source_banks(s,city,players,stage);
    if(!result && finish)level_shadow_finish_city(s);
    return result;
}
#endif
static void shadow_point(float out[3],const float *m,const float in[3])
{for(unsigned k=0;k<3;k++)out[k]=m[k*4]*in[0]+m[k*4+1]*in[1]+m[k*4+2]*in[2]+m[k*4+3];}
/* Only the synchronous renderer uses the main CPU's VFPU. Keep x, y and
   z in separate lanes and preserve the scalar multiply/add order. */
static void shadow_city_points(float (*out)[3],const float matrix[16],const float (*points)[3],const uint8_t *map,unsigned n)
{
#if defined(__PSP__) && !defined(JGR_SCALAR_RENDER_MATH)
    RenderMathState saved;
    render_math_begin(&saved);
    __asm__ volatile("lv.q C000, 0 + %0\nlv.q C010, 16 + %0\nlv.q C020, 32 + %0\n"
        : : "m"(*(const float (*)[16])matrix) : "memory");
    for(unsigned i=0;i<n;i++) {
        __asm__ volatile(
            "lv.s S100, 0 + %1\nlv.s S101, 4 + %1\nlv.s S102, 8 + %1\n"
            "vscl.t C200, R000, S100\nvscl.t C210, R001, S101\nvadd.t C200, C200, C210\n"
            "vscl.t C210, R002, S102\nvadd.t C200, C200, C210\nvadd.t C200, C200, R003\n"
            "sv.s S200, 0 + %0\nsv.s S201, 4 + %0\nsv.s S202, 8 + %0\n"
            : "=m"(out[i]) : "m"(points[map ? map[i]:i]) : "memory");
    }
    render_math_end(&saved);
#else
    for(unsigned i=0;i<n;i++)shadow_point(out[i],matrix,points[map ? map[i]:i]);
#endif
}
static void shadow_plane_lengths(float lengths[6],const float planes[6][4])
{
    if(!planes)return;
    for(unsigned i=0;i<6;i++) {
        const float *p=planes[i];lengths[i]=sqrtf(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
    }
}
static int shadow_sphere(const float c[3],float radius,const float planes[6][4],const float lengths[6])
{
    if(!planes)return 1;
    for(unsigned i=0;i<6;i++) {
        const float *p=planes[i];float d=p[0]*c[0]+p[1]*c[1]+p[2]*c[2]+p[3];
        if(d < -radius*lengths[i]-.05f)return 0;
    }return 1;
}
unsigned level_shadow_city_render(const LevelShadow *s,const float view[16],const float planes[6][4],float far_depth,
    LevelShadowVisible visible,void *visibility,LevelShadowSubmit submit,void *context)
{
    SHADOW_COST_SCOPE(cost,SC_CITY_CULL);
    if(!s||!s->city||!submit)return 0;
    /* Converter bounds the largest original model. Scratch is reused, never
       kept by the callback or allocated per placement. */
    float transformed[SHADOW_CITY_MAX_VERTICES][3],lengths[6];unsigned drawn=0;
    float z_bounds[SHADOW_CITY_ROTATIONS][2]={{0}};
    unsigned valid_bounds=0;
    shadow_plane_lengths(lengths,planes);
    for(unsigned i=0;i<s->city->placements;i++) {
        shadow_cost_add(SC_CITY_TESTS,1);
        const ShadowCityPlacement *p=s->placements+i;const ShadowCityModel *m=s->models+p->model;
        if(visible&&!visible(visibility,p)){shadow_cost_add(SC_SECTOR_REJECTS,1);continue;}
        float fallback_center[3];
        const float *center;
        if(s->city_prepared)center=s->city_prepared[i].center;
        else {shadow_point(fallback_center,p->matrix,m->center);center=fallback_center;}
        if(!shadow_sphere(center,m->radius,planes,lengths)){shadow_cost_add(SC_CITY_REJECTS,1);continue;}
        const ShadowCityMesh *mesh=NULL;
        {SHADOW_COST_SCOPE(transform_cost,SC_CITY_TRANSFORM);
        float matrix[16] __attribute__((aligned(16)));
        chars_affine_multiply_distinct(matrix,view,p->matrix);
        const float (*v)[3]=(const void *)(s->city_image+m->vertices);
        unsigned rotation=s->city_prepared ? s->city_prepared[i].rotation_slot:0;
        if(s->city_lods) {
            float depth=shadow_city_center_depth(view,center);
            float nearest=depth-m->radius,farthest=depth+m->radius;
            if(rotation && far_depth>0.f && shadow_city_has_tiers(s->city_lods,p->model)) {
                unsigned slot=rotation-1;
                if(!(valid_bounds&(1u<<slot))) {
                    shadow_city_linear_depth(matrix+8,v,m->nv,z_bounds[slot]);
                    valid_bounds|=1u<<slot;
                }
                nearest=-(z_bounds[slot][1]+matrix[11]);
                farthest=-(z_bounds[slot][0]+matrix[11]);
            }
            mesh=shadow_city_view_mesh(s->city_lods,p->model,depth,m->radius,far_depth,nearest,farthest);
        }
        const uint8_t *map=mesh ? (const void *)(mesh->indices+mesh->ni):NULL;
        shadow_city_points(transformed,matrix,v,map,mesh?mesh->nv:m->nv);
        shadow_cost_add(SC_CITY_VERTICES,mesh?mesh->nv:m->nv);}
        if(mesh)submit(context,transformed,mesh->nv,mesh->indices,mesh->ni);
        else submit(context,transformed,m->nv,(const void *)(s->city_image+m->indices),m->ni);
        drawn++;
    }return drawn;
}
unsigned level_shadow_city(const LevelShadow *s,const float view[16],const float planes[6][4],
    LevelShadowVisible visible,void *visibility,LevelShadowSubmit submit,void *context)
{
    return level_shadow_city_render(s,view,planes,0.f,visible,visibility,submit,context);
}
static void shadow_bind(const ShadowPlayerNode *b,CharPose *p)
{p->ev=b->eval;p->keyed=0;memcpy(p->pos,b->position,12);memcpy(p->ang,b->angle,12);memcpy(p->scl,b->scale,12);}
static void shadow_pose_channels(CharPose *p,const CharPose *keys)
{
    if(keys->keyed&1)memcpy(p->pos,keys->pos,12);
    if(keys->keyed&2)memcpy(p->ang,keys->ang,12);
    if(keys->keyed&4)memcpy(p->scl,keys->scl,12);
    p->ev&=~keys->keyed;p->keyed=keys->keyed;
}
static void shadow_local_light(float local_light[3],const float m[16],const float light[3])
{
    /* Cofactor-transposed light handles scale, reflection and shear. */
    for(unsigned k=0;k<3;k++) {
        unsigned a=(k+1)%3,b=(k+2)%3;
        local_light[k]=(m[4+a]*m[8+b]-m[8+a]*m[4+b])*light[0]+
            (m[8+a]*m[b]-m[a]*m[8+b])*light[1]+(m[a]*m[4+b]-m[4+a]*m[b])*light[2];
    }
}
/* ME jobs share the scalar builder with the synchronous adapter. Only the
   synchronous caller may access the main thread's profiling state. */
#if JGR_SHADOW_COST
static void shadow_actor_scope_end(ShadowCostScope *scope)
{if(scope->phase!=SC_NONE)shadow_cost_scope_end(scope);}
#define ACTOR_SCOPE(name,phase) ShadowCostScope name __attribute__((cleanup(shadow_actor_scope_end))) = \
    measure ? shadow_cost_scope_begin(phase):(ShadowCostScope){SC_NONE}
#else
#define ACTOR_SCOPE(name,phase) ((void)0)
#endif
static int shadow_player_submit(const float v[32][3],unsigned nv,const unsigned char (*triangles)[3],
    const float (*normals)[3],unsigned nt,const float local_light[3],const unsigned char *normal_bones,
    const float (*bone_lights)[3],const float light[3],float length,unsigned exits,
    const float exit_plane[4][3],const float exit_scale[4],float cap_far_limit,LevelShadowSubmit submit,void *context,int measure)
{
    float volume[64][3];
    float nearest=INFINITY,reach[4]={-INFINITY,-INFINITY,-INFINITY,-INFINITY};
    for(unsigned k=0;k<nv;k++) {
        if(v[k][2]<nearest)nearest=v[k][2];
        for(unsigned e=0;e<exits;e++) {
            const float *p=exit_plane[e];float d=p[0]*v[k][0]+p[1]*v[k][1]+p[2]*v[k][2];
            if(d>reach[e])reach[e]=d;
        }
    }
    float node_length=length;unsigned exit=0;
    if(nearest>=8.f) {
        float stop=length;
        for(unsigned e=0;e<exits;e++){float t=reach[e]*exit_scale[e]+.05f;if(t<stop){stop=t;exit=e;}}
        if(stop<=0){if(measure)shadow_cost_add(SC_PLAYER_REJECTS,1);return 0;}
        if(stop<length && nearest+fminf(light[2]*stop,0.f)>=8.f)node_length=stop;
    }
    /* The synchronous view can drop the far end when all its corners
       lie past one side of the viewport. Check the actual extrusion with
       a 20% screen margin and stay clear of the clipper's far-cap fan. */
    int omit_far_cap=cap_far_limit>0 && node_length<length;
    if(omit_far_cap) {
        const float *p=exit_plane[exit];
        float end[3]={light[0]*node_length,light[1]*node_length,light[2]*node_length};
        for(unsigned i=0;i<nv;i++) {
            float w=v[i][2]+end[2];
            if(!(w>=8.f && w<cap_far_limit &&
                 p[0]*(v[i][0]+end[0])+p[1]*(v[i][1]+end[1])+.6f*p[2]*w < -0.1f)) {
                omit_far_cap=0;break;
            }
        }
    }
    uint16_t indices[3072];int count;
    {ACTOR_SCOPE(volume_cost,SC_VOLUME);
     if(measure)shadow_cost_add(SC_VOLUME_TRIANGLES,nt);
     int clean=nearest>=1.f && nearest+fminf(light[2]*node_length,0.f)>=1.f;
     count=shadow_topology_volume_bindings(v,nv,triangles,clean?normals:NULL,nt,local_light,
         normal_bones,bone_lights,light,node_length,volume,indices,3072,omit_far_cap);}
    if(count<0)return -2;
    if(!count)return 0;
    {ACTOR_SCOPE(axis_cost,SC_PLAYER_TRANSFORM);
     for(unsigned k=0;k<nv*2;k++){volume[k][1]=-volume[k][1];volume[k][2]=-volume[k][2];}}
    submit(context,volume,nv*2,indices,count);return 1;
}
static void shadow_actor_space(ShadowActorJob *job,const float root[16],const float view[16],
    const float light_world[3],const float projection[16])
{
    float *light=job->light,*vroot=job->root;
    for(unsigned r=0;r<3;r++)light[r]=(r ? -1.f:1.f)*(view[r*4]*light_world[0]+view[r*4+1]*light_world[1]+view[r*4+2]*light_world[2]);
    chars_affine_multiply_distinct(vroot,view,root);
    for(unsigned k=4;k<12;k++)vroot[k]=-vroot[k];
    /* A closed cap at twice the visible screen extent remains off-screen.
       Only outward-facing sides can shorten an extrusion. No near/far cap
       is removed; near-intersecting limbs retain the source builder. */
    job->exits=0;job->cap_far_limit=0;
    if(projection && projection[0]>0 && projection[5]>0 && projection[14]==-1 && projection[15]==0 &&
       projection[1]==0 && projection[2]==0 && projection[4]==0 && projection[6]==0) {
        float tx=2.f/projection[0],ty=2.f/projection[5];
        const float sides[4][3]={{1,0,tx},{-1,0,tx},{0,1,ty},{0,-1,ty}};
        for(unsigned i=0;i<4;i++) {
            float d=sides[i][0]*light[0]+sides[i][1]*light[1]+sides[i][2]*light[2];
            if(d<-.0001f){memcpy(job->exit_plane[job->exits],sides[i],12);job->exit_scale[job->exits++]=-1.f/d;}
        }
    }
}
static void shadow_actor_bone(ShadowActorJob *job,int parent,unsigned bone,const CharPose *p)
{
    float local[16];
    chars_local_matrix(local,p->ev,p->pos,p->ang,p->scl);
    chars_affine_multiply_distinct(job->matrices[bone],parent<0?job->root:job->matrices[parent],local);
    shadow_local_light(job->bone_lights[bone],job->matrices[bone],job->light);
}

/* Proxy meshes store a bone for each vertex and each rigid normal. The
   source fallback has a single bone per mesh. Both emit identical finite
   volumes on the main CPU and ME. */
static int shadow_actor_piece(const ShadowActorJob *job,const LevelShadow *s,unsigned model,unsigned piece,
    LevelShadowSubmit submit,void *context,int measure)
{
    float v[32][3];unsigned nv,nt;
    const unsigned char (*triangles)[3],*normal_bones=NULL;
    const float (*normals)[3],*local_light=NULL;
    {ACTOR_SCOPE(transform_cost,SC_PLAYER_TRANSFORM);
    if(s->proxy) {
        const LevelShadowProxy *p=s->proxy;
        const ShadowProxyPiece *q=p->pieces+model*p->stride+piece;
        nv=q->nv;nt=q->nt;triangles=p->triangle+q->triangle;
        normals=p->normal+q->triangle;normal_bones=p->normal_bone+q->triangle;
        for(unsigned k=0;k<nv;k++) {
            const ShadowProxyVertex *b=p->vertex+q->vertex+k;
            shadow_point(v[k],job->matrices[b->bone],s->vertices[b->vertex]);
        }
    } else {
        unsigned node=s->ranges[model][0]+piece;const ShadowPlayerNode *b=s->nodes+node;
        nv=b->nv;if(!nv)return 0;
        const ShadowTopologyRange *topology=s->topology+node;
        nt=topology->count;triangles=s->triangles+topology->first;normals=s->normals+topology->first;
        local_light=job->bone_lights[piece];
        for(unsigned k=0;k<nv;k++)shadow_point(v[k],job->matrices[piece],s->vertices[b->v0+k]);
    }
    if(measure)shadow_cost_add(SC_PLAYER_VERTICES,nv);}
    return shadow_player_submit(v,nv,triangles,normals,nt,local_light,normal_bones,job->bone_lights,
        job->light,s->city->extrusion,job->exits,job->exit_plane,job->exit_scale,job->cap_far_limit,submit,context,measure);
}
int level_shadow_player(const LevelShadow *s,const Chars *bank,unsigned model,const CharPose *prepared,
    int motion,float frame,int motion2,float frame2,float blend,int overlay,float overlay_frame,float overlay_blend,
    const float root[16],const float view[16],const float light_world[3],const float projection[16],LevelShadowSubmit submit,void *context)
{
    SHADOW_COST_SCOPE(cost,SC_PLAYER_SETUP);
    if(!s||!s->player||!bank||!bank->h||model>=16||model>=bank->h->n_chars||!submit)return 0;
    unsigned first=s->ranges[model][0],n=s->ranges[model][1];const JgcChar *ch=bank->chars+model;
    if(ch->nbones!=n)return -1;
    ShadowActorJob job;unsigned meshes=0;
    shadow_actor_space(&job,root,view,light_world,projection);
    for(unsigned j=0;j<n;j++) {
        shadow_cost_add(SC_PLAYER_BONES,1);
        const ShadowPlayerNode *b=s->nodes+first+j;
        int parent=bank->bones[ch->bone0+j].parent;if(parent>=0)parent-=ch->bone0;
        if(parent!=b->parent)return -1;
        CharPose p;
        {SHADOW_COST_SCOPE(pose_cost,SC_PLAYER_POSE);
        shadow_bind(b,&p);
        if(prepared)shadow_pose_channels(&p,prepared+j);
        else {
            if((unsigned)motion<ch->nmotions)chars_overlay_pose(bank,ch,ch->motion0+motion,frame,j,1,&p);
            if((unsigned)motion2<ch->nmotions) {
                CharPose q;shadow_bind(b,&q);chars_overlay_pose(bank,ch,ch->motion0+motion2,frame2,j,1,&q);
                chars_blend_pose(&p,&q,blend);
            }
        }
        if((unsigned)overlay<ch->nmotions)chars_overlay_pose(bank,ch,ch->motion0+overlay,overlay_frame,j,overlay_blend,&p);}
        {SHADOW_COST_SCOPE(transform_cost,SC_PLAYER_TRANSFORM);
        shadow_actor_bone(&job,parent,j,&p);}
        if(s->proxy)continue;
        int result=shadow_actor_piece(&job,s,model,j,submit,context,1);
        if(result<0)return result;
        meshes+=(unsigned)result;
    }
    if(s->proxy) {
        for(unsigned j=0;j<s->proxy->count[model];j++) {
            int result=shadow_actor_piece(&job,s,model,j,submit,context,1);
            if(result<0)return result;
            meshes+=(unsigned)result;
        }
    }
    return (int)meshes;
}

int shadow_actor_snapshot(ShadowActorInput *out,const LevelShadow *s,const Chars *base,
    unsigned model,const CharPose *prepared,const float root[16],const Chars *overlay_bank,
    unsigned overlay_model,int overlay_motion,float overlay_frame,float overlay_blend)
{
    if(!out||!prepared||!s||!s->player||!s->city||!base||!base->h||
       model>=SHADOW_PLAYER_MODELS||model>=base->h->n_chars)return 0;
    unsigned first=s->ranges[model][0],bones=s->ranges[model][1];
    const JgcChar *ch=base->chars+model;
    if(!bones||bones>64||bones!=ch->nbones)return 0;
    for(unsigned i=0;i<bones;i++) {
        int parent=base->bones[ch->bone0+i].parent;
        if(parent>=0)parent-=(int)ch->bone0;
        if(parent!=s->nodes[first+i].parent)return 0;
    }
    out->model=model;out->bones=bones;out->overlay_bones=0;
    memcpy(out->root,root,sizeof out->root);
    memcpy(out->pose,prepared,bones*sizeof *prepared);
    if(overlay_blend>0 && overlay_bank && overlay_bank->h && overlay_model<overlay_bank->h->n_chars) {
        const JgcChar *over=overlay_bank->chars+overlay_model;
        if((unsigned)overlay_motion<over->nmotions) {
            /* An ordinary cached span can join another pose job. Select the
               frame pair once, then copy the exact source keys while their
               bank is alive. Interpolation and blending run on the worker. */
            CharSampleCursor cursor;
            chars_sample_prepare(overlay_bank,over,over->motion0+overlay_motion,overlay_frame,&cursor);
            unsigned frame[2]={(unsigned)cursor.k,(unsigned)cursor.k1};
            out->overlay_t=cursor.t;out->overlay_weight=overlay_blend;
            for(unsigned i=0;i<bones && i<over->nbones;i++) {
                const JgcChan *cn=cursor.channels+i;
                ShadowOverlayKeys *keys=out->overlay+i;
                keys->keyed=(cn->npos!=0) | ((cn->nang!=0)<<1) | ((cn->nscl!=0)<<2);
                if(!keys->keyed)continue;
                out->overlay_bones=i+1;
                for(unsigned f=0;f<2;f++) {
                    unsigned k=frame[f];
                    if(cn->npos)memcpy(keys->pos[f],cursor.keys+cn->off_pos+
                        (k<cn->npos?k:cn->npos-1)*sizeof keys->pos[f],sizeof keys->pos[f]);
                    if(cn->nang)memcpy(keys->ang[f],cursor.keys+cn->off_ang+
                        (k<cn->nang?k:cn->nang-1)*sizeof keys->ang[f],sizeof keys->ang[f]);
                    if(cn->nscl)memcpy(keys->scl[f],cursor.keys+cn->off_scl+
                        (k<cn->nscl?k:cn->nscl-1)*sizeof keys->scl[f],sizeof keys->scl[f]);
                }
            }
        }
    }
    return 1;
}

static void shadow_actor_pose(CharPose *p,const ShadowActorInput *actor,unsigned i,const ShadowPlayerNode *b)
{
    shadow_bind(b,p);
    if(i>=actor->overlay_bones || !actor->overlay[i].keyed) {
        shadow_pose_channels(p,actor->pose+i);
        return;
    }
    const ShadowOverlayKeys *keys=actor->overlay+i;
    float t=actor->overlay_t,weight=actor->overlay_weight;
    CharPose base=actor->pose[i],over=base;
    /* Missing channels retain the gameplay pose (even where it differs from
       the shadow bind). Integer angles use wrapped s16 deltas at both stages. */
    for(unsigned k=0;k<3;k++) {
        if(keys->keyed&1)over.pos[k]=keys->pos[0][k]+(keys->pos[1][k]-keys->pos[0][k])*t;
        if(keys->keyed&2)over.ang[k]=keys->ang[0][k]+(int)((short)(keys->ang[1][k]-keys->ang[0][k])*t);
        if(keys->keyed&4)over.scl[k]=keys->scl[0][k]+(keys->scl[1][k]-keys->scl[0][k])*t;
    }
    over.keyed|=keys->keyed;
    chars_blend_pose(&base,&over,weight);
    shadow_pose_channels(p,&base);
}

int shadow_actor_job_step(ShadowActorJob *job,const LevelShadow *s,const ShadowActorInput *actor,
    const float view[16],const float projection[16],int current_view,LevelShadowSubmit submit,void *context)
{
    if(!job->phase) {
        if(!s||!s->player||!s->city||!submit||actor->model>=SHADOW_PLAYER_MODELS||
           !actor->bones||actor->bones>64||actor->bones!=s->ranges[actor->model][1])return -1;
        const float *raw=s->city->light;
        float norm=sqrtf(raw[0]*raw[0]+raw[1]*raw[1]+raw[2]*raw[2]);
        float light[3]={raw[0]/norm,raw[1]/norm,raw[2]/norm};
        shadow_actor_space(job,actor->root,view,light,projection);
        if(current_view && s->city->stage==6 && job->exits) {
            float lens[4];
            if(shadow_winding_projection(lens,projection) && lens[2]<-1.f && lens[3]<0.f)
                job->cap_far_limit=.75f*lens[3]/(1.f+lens[2]);
        }
        job->bone=job->piece=0;job->phase=1;
        return 0;
    }
    if(job->phase==1) {
        unsigned first=s->ranges[actor->model][0];
        for(unsigned work=0;work<4 && job->bone<actor->bones;work++,job->bone++) {
            unsigned i=job->bone;const ShadowPlayerNode *b=s->nodes+first+i;
            CharPose p;shadow_actor_pose(&p,actor,i,b);
            shadow_actor_bone(job,b->parent,i,&p);
        }
        if(job->bone==actor->bones)job->phase=2;
        return 0;
    }
    unsigned pieces=s->proxy?s->proxy->count[actor->model]:actor->bones;
    if(job->piece<pieces) {
        int result=shadow_actor_piece(job,s,actor->model,job->piece++,submit,context,0);
        if(result<0)return -1;
    }
    return job->piece==pieces;
}
