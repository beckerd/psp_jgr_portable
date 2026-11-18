/* Prepare the skinned shadow casters from the original PLAY bind geometry. */
#include "portable_shadow_proxy_bake.h"
#include "shadow_proxy_disk.h"
#include "charpose.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const uint32_t (*ranges)[2];
    const ShadowPlayerNode *nodes;
    const float (*vertices)[3];
    unsigned triangle_counts[SHADOW_PLAYER_MODELS*20];
} ShadowBakeSource;

/* Incremental hull of at most 32 authored points. Validate the tetrahedron
   seed and each outward face. Skin bindings remain per vertex. */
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
            if(proxy_side(h,f,h->point[i])<=1e-7){memmove(h->faces[out++],f,3);continue;}
            for(unsigned k=0;k<3;k++) {
                unsigned a=f[k],b=f[(k+1)%3],e;
                for(e=0;e<ne;e++)if(edges[e][0]==b&&edges[e][1]==a)break;
                if(e<ne){memmove(edges[e],edges[--ne],2);}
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
    for(unsigned i=0;i<h->nv;i++)if(used[i]){map[i]=(unsigned char)n;memmove(h->point[n],h->point[i],12);h->bind[n++]=h->bind[i];}
    if(n<4||h->nt!=2*n-4)return 0;
    for(unsigned j=0;j<h->nt;j++)for(unsigned k=0;k<3;k++)h->faces[j][k]=map[h->faces[j][k]];
    h->nv=n;return 1;
}
static const unsigned char proxy_groups[10][3]={{1,8,9},{10,11,255},{2,255,255},{3,4,255},{5,255,255},{6,7,255},{12,13,255},{14,15,255},{16,17,255},{18,19,255}};
static int proxy_group(const ShadowBakeSource *s,unsigned first,unsigned group,const float matrices[20][16],ProxyHull *h)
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
static ShadowPlayerProxy *shadow_proxy_build(const ShadowBakeSource *s)
{
    static const signed char parent[20]={-1,0,1,2,3,1,5,6,1,8,9,10,9,12,13,14,9,16,17,18};
    /* Combo's three empty right-arm nodes produce nine pieces. */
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
                const ShadowPlayerNode *b=s->nodes+first+j;
                /* The authored shadow skeletons have only translation and scale in
                   their rest pose. Animation rotations are applied at draw time. */
                float local[16]={0};local[15]=1.f;
                for(unsigned k=0;k<3;k++) {
                    local[k*5]=(b->eval&4)?1.f:b->scale[k];
                    if(!(b->eval&1))local[k*4+3]=b->position[k];
                }
                if(b->parent<0)memcpy(matrices[j],local,sizeof local);
                else chars_affine_multiply_distinct(matrices[j],matrices[b->parent],local);
                source_vertices+=b->nv;source_triangles+=s->triangle_counts[first+j];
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
            if(vertices>65535||triangles>65535||bytes>SHADOW_PROXY_MAX_BYTES)goto failed;
            p=calloc(1,bytes);if(!p)return NULL;p->bytes=(unsigned)bytes;p->vertices=vertices;p->triangles=triangles;
            p->vertex=(void *)(p+1);p->triangle=(void *)(p->vertex+vertices);p->normal_bone=(void *)(p->triangle+triangles);p->normal=(void *)(p->normal_bone+triangles);
        }else if(vo!=vertices||to!=triangles)goto failed;
    }
    return p;
failed:free(p);return NULL;
}

static int finite_point(const float xyz[3])
{
    for(unsigned k=0;k<3;k++)
        if(!isfinite(xyz[k]) || fabsf(xyz[k])>1e7f)return 0;
    return 1;
}

static int shadow_bake_source(ShadowBakeSource *bank,const void *data,size_t size)
{
    if(!data || (uintptr_t)data%4 || size<sizeof(ShadowPlayerHeader) || size>SHADOW_ASSET_MAX_BYTES)return -1;
    const ShadowPlayerHeader *h=data;
    if(memcmp(h->magic,"PSH1",4) || h->size!=size ||
       h->nodes!=SHADOW_PLAYER_MODELS*20 || h->vertices>32768 || h->indices>196608 ||
       h->off_nodes!=sizeof *h+SHADOW_PLAYER_MODELS*2*sizeof(uint32_t) ||
       h->off_vertices!=h->off_nodes+h->nodes*sizeof(ShadowPlayerNode) ||
       h->off_indices!=h->off_vertices+h->vertices*12 || size!=h->off_indices+h->indices*2)return -1;
    const unsigned char *bytes=data;
    bank->ranges=(const void *)(bytes+sizeof *h);
    bank->nodes=(const void *)(bytes+h->off_nodes);
    bank->vertices=(const void *)(bytes+h->off_vertices);
    const int16_t *indices=(const void *)(bytes+h->off_indices);
    for(unsigned model=0;model<SHADOW_PLAYER_MODELS;model++)
        if(bank->ranges[model][0]!=model*20 || bank->ranges[model][1]!=20)return -1;
    for(unsigned i=0;i<h->vertices;i++)if(!finite_point(bank->vertices[i]))return -1;
    unsigned vertex=0,index=0;
    for(unsigned i=0;i<h->nodes;i++) {
        const ShadowPlayerNode *node=bank->nodes+i;
        if(node->v0!=vertex || node->nv>32 || node->nv>h->vertices-vertex ||
           node->i0!=index || node->ni>512 || node->ni>h->indices-index ||
           node->strips>64 || !!node->nv!=!!node->strips ||
           !finite_point(node->position) || !finite_point(node->scale))return -1;
        if(!(node->eval&2) && (node->angle[0] || node->angle[1] || node->angle[2]))return -1;
        unsigned at=0,faces=0;
        for(unsigned strip=0;strip<node->strips;strip++) {
            if(at>=node->ni)return -1;
            int length=abs(indices[index+at++]);
            if(length<3 || (unsigned)length>node->ni-at)return -1;
            faces+=(unsigned)length-2;
            for(int k=0;k<length;k++)if((unsigned)indices[index+at++]>=node->nv)return -1;
        }
        if(at!=node->ni)return -1;
        bank->triangle_counts[i]=faces;
        vertex+=node->nv;
        index+=node->ni;
    }
    return vertex==h->vertices && index==h->indices ? 0:-1;
}

int jgr_shadow_proxy_bake(const void *source,size_t size,FILE *output)
{
    ShadowBakeSource bank;
    if(!output || shadow_bake_source(&bank,source,size))return -1;
    ShadowPlayerProxy *proxy=shadow_proxy_build(&bank);
    if(!proxy)return -1;
    ShadowProxyDiskHeader disk={.magic={'S','P','X','1'},
        .source_hash=shadow_proxy_source_hash(source,size),
        .vertices=proxy->vertices,.triangles=proxy->triangles};
    memcpy(disk.count,proxy->count,sizeof disk.count);
    memcpy(disk.pieces,proxy->pieces,sizeof disk.pieces);
    disk.size=sizeof disk+disk.vertices*sizeof *proxy->vertex+
              disk.triangles*(sizeof *proxy->triangle+sizeof *proxy->normal_bone+sizeof *proxy->normal);
    int ok=fwrite(&disk,sizeof disk,1,output)==1 &&
        fwrite(proxy->vertex,sizeof *proxy->vertex,disk.vertices,output)==disk.vertices &&
        fwrite(proxy->triangle,sizeof *proxy->triangle,disk.triangles,output)==disk.triangles &&
        fwrite(proxy->normal_bone,sizeof *proxy->normal_bone,disk.triangles,output)==disk.triangles &&
        fwrite(proxy->normal,sizeof *proxy->normal,disk.triangles,output)==disk.triangles;
    free(proxy);
    return ok?0:-1;
}

#ifdef JGR_SHADOW_PROXY_BAKE_CLI
#include <sys/stat.h>
#include <unistd.h>
int main(int argc,char **argv)
{
    if(argc!=3) {
        fprintf(stderr,"Usage: %s playershadows.bin playershadowproxy.bin\n",argv[0]);
        return 1;
    }
    FILE *input=fopen(argv[1],"rb");
    if(!input){perror(argv[1]);return 1;}
    struct stat src,dst;
    if(fstat(fileno(input),&src) || (!stat(argv[2],&dst) && src.st_dev==dst.st_dev && src.st_ino==dst.st_ino)) {
        fprintf(stderr,"The output must be a separate file from the player shadow bank\n");
        fclose(input);
        return 1;
    }
    long length=fseek(input,0,SEEK_END)?-1:ftell(input);
    unsigned char *source=length>0 && length<=SHADOW_ASSET_MAX_BYTES ? malloc(length):NULL;
    rewind(input);
    int ready=source && fread(source,1,length,input)==(size_t)length;
    fclose(input);
    if(!ready){fprintf(stderr,"Could not read player shadow bank\n");free(source);return 1;}
    const char suffix[]=".XXXXXX";
    char *temporary=malloc(strlen(argv[2])+sizeof suffix);
    if(!temporary){free(source);return 1;}
    strcpy(temporary,argv[2]);
    strcat(temporary,suffix);
    int fd=mkstemp(temporary);
    FILE *output=fd<0?NULL:fdopen(fd,"wb");
    int result=-1;
    if(output) {
        result=jgr_shadow_proxy_bake(source,(size_t)length,output);
        if(fclose(output))result=-1;
        if(!result)result=rename(temporary,argv[2]);
    }else if(fd>=0)close(fd);
    if(result) {
        fprintf(stderr,"Could not bake player shadow shapes\n");
        if(fd>=0)unlink(temporary);
    }
    free(temporary);
    free(source);
    return result?1:0;
}
#endif

