#include "level_shadow.h"
#include "shadow_actor_job.h"
#include "source_shadow.h"
#include "shadow_topology.h"
#include "shadow_cost.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *shadow_read(const char *path,unsigned *size)
{
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    if(fseek(f,0,SEEK_END)){fclose(f);return NULL;}
    long n=ftell(f);rewind(f);
    if(n<32 || (unsigned long)n>SHADOW_ASSET_MAX_BYTES){fclose(f);return NULL;}
    unsigned char *p=malloc(n);
    if(p && fread(p,1,n,f)!=(unsigned)n){free(p);p=NULL;}
    fclose(f);*size=(unsigned)n;return p;
}
static int finite_values(const float *v,unsigned n)
{for(unsigned i=0;i<n;i++)if(!isfinite(v[i]) || fabsf(v[i])>1e7f)return 0;return 1;}

#if !defined(JGR_SHADOW_SOURCE_PROXY) || !JGR_SHADOW_SOURCE_PROXY
/* Incremental hull of at most 32 authored points, once at load. The small
   tetrahedron seed and every outward face are checked before use. No frame
   allocates memory or constructs a hull. Skin bindings remain per vertex. */
typedef struct {float point[32][3];ShadowProxyVertex bind[32];unsigned char faces[60][3];unsigned nv,nt;} ProxyHull;
static double proxy_side(const ProxyHull *h,const unsigned char f[3],const float p[3])
{
    const float *a=h->point[f[0]],*b=h->point[f[1]],*c=h->point[f[2]];
    double ab[3],ac[3],ap[3];for(unsigned k=0;k<3;k++){ab[k]=(double)b[k]-a[k];ac[k]=(double)c[k]-a[k];ap[k]=(double)p[k]-a[k];}
    return (ab[1]*ac[2]-ab[2]*ac[1])*ap[0]+(ab[2]*ac[0]-ab[0]*ac[2])*ap[1]+(ab[0]*ac[1]-ab[1]*ac[0])*ap[2];
}
static int proxy_hull(ProxyHull *h)
{
    if(h->nv<4||h->nv>32)return 0;
    unsigned seed[4]={0,0,0,0};double best=0;
    for(unsigned i=1;i<h->nv;i++){double d=0;for(unsigned k=0;k<3;k++){double e=(double)h->point[i][k]-h->point[0][k];d+=e*e;}if(d>best){best=d;seed[1]=i;}}
    if(best<1e-10)return 0;
    best=0;
    for(unsigned i=0;i<h->nv;i++) {
        double a[3],b[3],d=0;for(unsigned k=0;k<3;k++){a[k]=(double)h->point[seed[1]][k]-h->point[0][k];b[k]=(double)h->point[i][k]-h->point[0][k];}
        for(unsigned k=0;k<3;k++){double e=a[(k+1)%3]*b[(k+2)%3]-a[(k+2)%3]*b[(k+1)%3];d+=e*e;}if(d>best){best=d;seed[2]=i;}
    }
    if(best<1e-10)return 0;
    unsigned char face[3]={0,(unsigned char)seed[1],(unsigned char)seed[2]};best=0;
    for(unsigned i=0;i<h->nv;i++){double d=fabs(proxy_side(h,face,h->point[i]));if(d>best){best=d;seed[3]=i;}}
    if(best<1e-8)return 0;
    float inside[3];for(unsigned k=0;k<3;k++){inside[k]=0;for(unsigned i=0;i<4;i++)inside[k]+=h->point[seed[i]][k]*.25f;}
    h->nt=0;
    for(unsigned omit=0;omit<4;omit++) {
        unsigned char *f=h->faces[h->nt++];unsigned at=0;for(unsigned j=0;j<4;j++)if(j!=omit)f[at++]=(unsigned char)seed[j];
        if(proxy_side(h,f,inside)>0){unsigned char t=f[1];f[1]=f[2];f[2]=t;}
    }
    for(unsigned i=0;i<h->nv;i++) {
        unsigned char edges[180][2];unsigned ne=0,out=0;
        for(unsigned j=0;j<h->nt;j++) {
            unsigned char *f=h->faces[j];
            if(proxy_side(h,f,h->point[i])<=1e-7){memcpy(h->faces[out++],f,3);continue;}
            for(unsigned k=0;k<3;k++) {
                unsigned a=f[k],b=f[(k+1)%3],e;
                for(e=0;e<ne;e++)if(edges[e][0]==b&&edges[e][1]==a)break;
                if(e<ne){memcpy(edges[e],edges[--ne],2);}
                else {if(ne>=180)return 0;edges[ne][0]=(unsigned char)a;edges[ne++][1]=(unsigned char)b;}
            }
        }
        if(out+ne>60)return 0;
        for(unsigned e=0;e<ne;e++){h->faces[out][0]=edges[e][0];h->faces[out][1]=edges[e][1];h->faces[out++][2]=(unsigned char)i;}
        h->nt=out;
    }
    /* Reject a degenerate/nonmanifold result, including same-directed edges.
       Also ensure the hull still encloses every authored input point. */
    unsigned char used[32]={0};unsigned n=0;
    for(unsigned j=0;j<h->nt;j++) {
        const unsigned char *f=h->faces[j];if(proxy_side(h,f,inside)>=-1e-9)return 0;
        for(unsigned i=0;i<h->nv;i++)if(proxy_side(h,f,h->point[i])>2e-6)return 0;
        for(unsigned k=0;k<3;k++) {
            unsigned a=f[k],b=f[(k+1)%3],reverse=0,same=0;
            for(unsigned t=0;t<h->nt;t++)for(unsigned e=0;e<3;e++){const unsigned char *q=h->faces[t];reverse+=q[e]==b&&q[(e+1)%3]==a;same+=q[e]==a&&q[(e+1)%3]==b;}
            if(reverse!=1||same!=1)return 0;
            used[a]=1;
        }
    }
    unsigned char map[32];
    for(unsigned i=0;i<h->nv;i++)if(used[i]){map[i]=(unsigned char)n;memcpy(h->point[n],h->point[i],12);h->bind[n++]=h->bind[i];}
    if(n<4||h->nt!=2*n-4)return 0;
    for(unsigned j=0;j<h->nt;j++)for(unsigned k=0;k<3;k++)h->faces[j][k]=map[h->faces[j][k]];
    h->nv=n;return 1;
}
static const unsigned char proxy_groups[10][3]={{1,8,9},{10,11,255},{2,255,255},{3,4,255},{5,255,255},{6,7,255},{12,13,255},{14,15,255},{16,17,255},{18,19,255}};
static int proxy_group(const LevelShadow *s,unsigned first,unsigned group,const float matrices[20][16],ProxyHull *h)
{
    memset(h,0,sizeof *h);
    for(unsigned g=0;g<3&&proxy_groups[group][g]!=255;g++) {
        unsigned j=proxy_groups[group][g];const ShadowPlayerNode *b=s->nodes+first+j;
        if(b->nv>32-h->nv)return 0;
        for(unsigned i=0;i<b->nv;i++) {
            unsigned at=h->nv++;h->bind[at].vertex=(uint16_t)(b->v0+i);h->bind[at].bone=(unsigned char)j;
            const float *m=matrices[j],*v=s->vertices[b->v0+i];
            for(unsigned k=0;k<3;k++)h->point[at][k]=m[k*4]*v[0]+m[k*4+1]*v[1]+m[k*4+2]*v[2]+m[k*4+3];
        }
    }
    return !h->nv||proxy_hull(h);
}
static ShadowPlayerProxy *shadow_proxy_build(const LevelShadow *s)
{
    static const signed char parent[20]={-1,0,1,2,3,1,5,6,1,8,9,10,9,12,13,14,9,16,17,18};
    /* Recognise the gameplay PLAY skeleton, leaving other/synthetic banks on
       the source path. Combo's three empty right-arm nodes produce 9 pieces. */
    for(unsigned m=0;m<16;m++) {
        unsigned first=s->ranges[m][0];if(s->ranges[m][1]!=20)return NULL;
        for(unsigned j=0;j<20;j++)if(s->nodes[first+j].parent!=parent[j])return NULL;
        if(s->nodes[first].nv)return NULL;
    }
    unsigned vertices=0,triangles=0;ShadowPlayerProxy *p=NULL;
    for(unsigned pass=0;pass<2;pass++) {
        unsigned vo=0,to=0;
        for(unsigned m=0;m<16;m++) {
            unsigned first=s->ranges[m][0],count=0,source_vertices=0,source_triangles=0,mv=0,mt=0;float matrices[20][16];
            for(unsigned j=0;j<20;j++) {
                const ShadowPlayerNode *b=s->nodes+first+j;float local[16];int angles[3];
                memcpy(angles,b->angle,sizeof angles);
                chars_local_matrix(local,b->eval,b->position,angles,b->scale);
                if(b->parent<0)memcpy(matrices[j],local,sizeof local);
                else chars_affine_multiply_distinct(matrices[j],matrices[b->parent],local);
                source_vertices+=b->nv;source_triangles+=s->topology[first+j].count;
            }
            for(unsigned g=0;g<10;g++) {
                ProxyHull h;if(!proxy_group(s,first,g,matrices,&h))goto failed;if(!h.nv)continue;
                if(pass) {
                    ShadowProxyPiece *q=&p->pieces[m][count];q->vertex=(uint16_t)vo;q->triangle=(uint16_t)to;q->nv=(unsigned char)h.nv;q->nt=(unsigned char)h.nt;
                    memcpy(p->vertex+vo,h.bind,h.nv*sizeof *h.bind);memcpy(p->triangle+to,h.faces,h.nt*sizeof *h.faces);
                    for(unsigned t=0;t<h.nt;t++) {
                        const unsigned char *f=h.faces[t];unsigned bone=h.bind[f[0]].bone;
                        p->normal_bone[to+t]=bone==h.bind[f[1]].bone&&bone==h.bind[f[2]].bone?(unsigned char)bone:255;
                        if(p->normal_bone[to+t]!=255) {
                            const float *a=s->vertices[h.bind[f[0]].vertex],*b=s->vertices[h.bind[f[1]].vertex],*c=s->vertices[h.bind[f[2]].vertex];float ab[3],bc[3];
                            for(unsigned k=0;k<3;k++){ab[k]=b[k]-a[k];bc[k]=c[k]-b[k];}
                            for(unsigned k=0;k<3;k++)p->normal[to+t][k]=ab[(k+1)%3]*bc[(k+2)%3]-ab[(k+2)%3]*bc[(k+1)%3];
                        }
                    }
                }
                vo+=h.nv;to+=h.nt;mv+=h.nv;mt+=h.nt;count++;
            }
            if(count<8||count>10||mv>=source_vertices||mt>=source_triangles)goto failed;
            if(pass)p->count[m]=(unsigned char)count;
        }
        if(!pass) {
            vertices=vo;triangles=to;
            size_t bytes=sizeof *p+vertices*sizeof *p->vertex+triangles*(sizeof *p->triangle+sizeof *p->normal_bone+sizeof *p->normal);
            if(vertices>65535||triangles>65535||bytes>96*1024)goto failed;
            p=calloc(1,bytes);if(!p)return NULL;p->bytes=(unsigned)bytes;p->vertices=vertices;p->triangles=triangles;
            p->vertex=(void *)(p+1);p->triangle=(void *)(p->vertex+vertices);p->normal_bone=(void *)(p->triangle+triangles);p->normal=(void *)(p->normal_bone+triangles);
        }else if(vo!=vertices||to!=triangles)goto failed;
    }
    return p;
failed:free(p);return NULL;
}

#endif
void level_shadow_free(LevelShadow *s)
{free(s->proxy);free(s->city_image);free(s->player_image);free(s->topology);free(s->triangles);free(s->normals);memset(s,0,sizeof *s);}
int level_shadow_load(LevelShadow *s,const char *city,const char *players,unsigned stage)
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
        for(unsigned j=0;j<m->ni;j++)if(ix[j]>=m->nv)goto invalid;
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
    /* Decode signed strips only once. Three bytes retain every triangle's
       ordered vertices/edges, including duplicate and degenerate faces.
       Active adjacency still depends on this frame's light-facing tests. */
    if(triangles) {
        s->triangles=malloc(triangles*sizeof *s->triangles);if(!s->triangles)goto invalid;
        s->normals=malloc(triangles*sizeof *s->normals);if(!s->normals)goto invalid;
        for(unsigned j=0;j<b->nodes;j++) {
            const ShadowPlayerNode *p=s->nodes+j;unsigned at=0,out=s->topology[j].first;
            for(unsigned strip=0;strip<p->strips;strip++) {
                int count=s->strips[p->i0+at++],flip=count<0;if(flip)count=-count;
                for(int t=0;t<count-2;t++) {
                    unsigned char *face=s->triangles[out++];const int16_t *ix=s->strips+p->i0+at+t;
                    face[0]=ix[0];face[1]=ix[((t&1)^flip)?2:1];face[2]=ix[((t&1)^flip)?1:2];
                    const float (*v)[3]=s->vertices+p->v0;float ab[3],bc[3];
                    for(unsigned k=0;k<3;k++){ab[k]=v[face[1]][k]-v[face[0]][k];bc[k]=v[face[2]][k]-v[face[1]][k];}
                    for(unsigned k=0;k<3;k++)s->normals[out-1][k]=ab[(k+1)%3]*bc[(k+2)%3]-ab[(k+2)%3]*bc[(k+1)%3];
                }
                at+=(unsigned)count;
            }
        }
    }
    s->topology_bytes=b->nodes*sizeof *s->topology+triangles*(sizeof *s->triangles+sizeof *s->normals);
#if !defined(JGR_SHADOW_SOURCE_PROXY) || !JGR_SHADOW_SOURCE_PROXY
    s->proxy=shadow_proxy_build(s);
    if(s->proxy) {
        free(s->topology);free(s->triangles);free(s->normals);
        s->topology=NULL;s->triangles=NULL;s->normals=NULL;
        s->topology_bytes=s->proxy->bytes;
    }
#endif
    return 0;
invalid:level_shadow_free(s);return -1;
}
static void shadow_point(float out[3],const float *m,const float in[3])
{for(unsigned k=0;k<3;k++)out[k]=m[k*4]*in[0]+m[k*4+1]*in[1]+m[k*4+2]*in[2]+m[k*4+3];}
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
unsigned level_shadow_city(const LevelShadow *s,const float view[16],const float planes[6][4],
    LevelShadowVisible visible,void *visibility,LevelShadowSubmit submit,void *context)
{
    SHADOW_COST_SCOPE(cost,SC_CITY_CULL);
    if(!s||!s->city||!submit)return 0;
    /* Converter bounds the largest original model. Scratch is reused, never
       kept by the callback or allocated per placement. */
    float transformed[SHADOW_CITY_MAX_VERTICES][3],lengths[6];unsigned drawn=0;
    shadow_plane_lengths(lengths,planes);
    for(unsigned i=0;i<s->city->placements;i++) {
        shadow_cost_add(SC_CITY_TESTS,1);
        const ShadowCityPlacement *p=s->placements+i;const ShadowCityModel *m=s->models+p->model;
        if(visible&&!visible(visibility,p)){shadow_cost_add(SC_SECTOR_REJECTS,1);continue;}
        float center[3];shadow_point(center,p->matrix,m->center);
        if(!shadow_sphere(center,m->radius,planes,lengths)){shadow_cost_add(SC_CITY_REJECTS,1);continue;}
        {SHADOW_COST_SCOPE(transform_cost,SC_CITY_TRANSFORM);
        float matrix[16];chars_affine_multiply_distinct(matrix,view,p->matrix);
        const float (*v)[3]=(const void *)(s->city_image+m->vertices);
        for(unsigned j=0;j<m->nv;j++)shadow_point(transformed[j],matrix,v[j]);
        shadow_cost_add(SC_CITY_VERTICES,m->nv);}
        submit(context,transformed,m->nv,(const void *)(s->city_image+m->indices),m->ni);drawn++;
    }return drawn;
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
    const float exit_plane[4][3],const float exit_scale[4],LevelShadowSubmit submit,void *context,int measure)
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
    float node_length=length;
    if(nearest>=8.f) {
        float stop=length;
        for(unsigned e=0;e<exits;e++){float t=reach[e]*exit_scale[e]+.05f;if(t<stop)stop=t;}
        if(stop<=0){if(measure)shadow_cost_add(SC_PLAYER_REJECTS,1);return 0;}
        if(stop<length && nearest+fminf(light[2]*stop,0.f)>=8.f)node_length=stop;
    }
    uint16_t indices[3072];int count;
    {ACTOR_SCOPE(volume_cost,SC_VOLUME);
     if(measure)shadow_cost_add(SC_VOLUME_TRIANGLES,nt);
     int clean=nearest>=1.f && nearest+fminf(light[2]*node_length,0.f)>=1.f;
     count=shadow_topology_volume_bindings(v,nv,triangles,clean?normals:NULL,nt,local_light,
         normal_bones,bone_lights,light,node_length,volume,indices,3072);}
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
    job->exits=0;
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
        const ShadowPlayerProxy *p=s->proxy;
        const ShadowProxyPiece *q=&p->pieces[model][piece];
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
        job->light,s->city->extrusion,job->exits,job->exit_plane,job->exit_scale,submit,context,measure);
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
    const float view[16],const float projection[16],LevelShadowSubmit submit,void *context)
{
    if(!job->phase) {
        if(!s||!s->player||!s->city||!submit||actor->model>=SHADOW_PLAYER_MODELS||
           !actor->bones||actor->bones>64||actor->bones!=s->ranges[actor->model][1])return -1;
        const float *raw=s->city->light;
        float norm=sqrtf(raw[0]*raw[0]+raw[1]*raw[1]+raw[2]*raw[2]);
        float light[3]={raw[0]/norm,raw[1]/norm,raw[2]/norm};
        shadow_actor_space(job,actor->root,view,light,projection);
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
