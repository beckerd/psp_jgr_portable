#include "level_shadow.h"
#include "source_shadow.h"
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
void level_shadow_free(LevelShadow *s)
{free(s->city_image);free(s->player_image);memset(s,0,sizeof *s);}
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
    unsigned node=0,vertex=0,index=0;
    for(unsigned model=0;model<SHADOW_PLAYER_MODELS;model++) {
        unsigned n=s->ranges[model][1];
        if(s->ranges[model][0]!=node||!n||n>64||n>b->nodes-node)goto invalid;
        for(unsigned j=0;j<n;j++,node++) {
            const ShadowPlayerNode *p=s->nodes+node;
            if(p->parent<-1||p->parent>=(int)j||p->nv>32||p->ni>512||p->strips>64||p->v0!=vertex||p->i0!=index||
               p->nv>b->vertices-vertex||p->ni>b->indices-index||!finite_values(p->position,3)||!finite_values(p->scale,3))goto invalid;
            unsigned at=0;
            for(unsigned strip=0;strip<p->strips;strip++) {
                if(at>=p->ni)goto invalid;
                int count=s->strips[index+at++];if(count<0)count=-count;
                if(count<3||(unsigned)count>p->ni-at)goto invalid;
                for(int k=0;k<count;k++)if((unsigned)s->strips[index+at++]>=p->nv)goto invalid;
            }
            if(at!=p->ni || (!!p->nv != !!p->strips))goto invalid;
            vertex+=p->nv;index+=p->ni;
        }
    }
    if(node!=b->nodes||vertex!=b->vertices||index!=b->indices||!finite_values(&s->vertices[0][0],vertex*3))goto invalid;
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
    if(!s||!s->city||!submit)return 0;
    /* Converter bounds the largest original model. Scratch is reused, never
       kept by the callback or allocated per placement. */
    float transformed[SHADOW_CITY_MAX_VERTICES][3],lengths[6];unsigned drawn=0;
    shadow_plane_lengths(lengths,planes);
    for(unsigned i=0;i<s->city->placements;i++) {
        const ShadowCityPlacement *p=s->placements+i;const ShadowCityModel *m=s->models+p->model;
        if(visible&&!visible(visibility,p))continue;
        float center[3];shadow_point(center,p->matrix,m->center);
        if(!shadow_sphere(center,m->radius,planes,lengths))continue;
        float matrix[16];chars_affine_multiply_distinct(matrix,view,p->matrix);
        const float (*v)[3]=(const void *)(s->city_image+m->vertices);
        for(unsigned j=0;j<m->nv;j++)shadow_point(transformed[j],matrix,v[j]);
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
int level_shadow_player(const LevelShadow *s,const Chars *bank,unsigned model,const CharPose *prepared,
    int motion,float frame,int motion2,float frame2,float blend,int overlay,float overlay_frame,float overlay_blend,
    const float root[16],const float view[16],const float light_world[3],const float planes[6][4],LevelShadowSubmit submit,void *context)
{
    if(!s||!s->player||!bank||!bank->h||model>=16||model>=bank->h->n_chars||!submit)return 0;
    unsigned first=s->ranges[model][0],n=s->ranges[model][1];const JgcChar *ch=bank->chars+model;
    if(ch->nbones!=n)return -1;
    float matrices[64][16],light[3],length=s->city->extrusion,lengths[6],offset[3];unsigned meshes=0;
    shadow_plane_lengths(lengths,planes);
    for(unsigned r=0;r<3;r++)offset[r]=light_world[r]*length;
    for(unsigned r=0;r<3;r++)light[r]=(r ? -1.f:1.f)*(view[r*4]*light_world[0]+view[r*4+1]*light_world[1]+view[r*4+2]*light_world[2]);
    for(unsigned j=0;j<n;j++) {
        const ShadowPlayerNode *b=s->nodes+first+j;
        int parent=bank->bones[ch->bone0+j].parent;if(parent>=0)parent-=ch->bone0;
        if(parent!=b->parent)return -1;
        CharPose p;shadow_bind(b,&p);
        if(prepared)shadow_pose_channels(&p,prepared+j);
        else {
            if((unsigned)motion<ch->nmotions)chars_overlay_pose(bank,ch,ch->motion0+motion,frame,j,1,&p);
            if((unsigned)motion2<ch->nmotions) {
                CharPose q;shadow_bind(b,&q);chars_overlay_pose(bank,ch,ch->motion0+motion2,frame2,j,1,&q);
                chars_blend_pose(&p,&q,blend);
            }
        }
        if((unsigned)overlay<ch->nmotions)chars_overlay_pose(bank,ch,ch->motion0+overlay,overlay_frame,j,overlay_blend,&p);
        float local[16];chars_local_matrix(local,p.ev,p.pos,p.ang,p.scl);
        chars_affine_multiply_distinct(matrices[j],parent<0?root:matrices[parent],local);
        if(!b->nv)continue;
        /* Include BOTH ends in the bound: an off-screen skater can cast an
           on-screen shadow. No distance LOD or reduced update frequency. */
        float v[32][3],volume[64][3],low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
        for(unsigned k=0;k<b->nv;k++) {
            float world[3];shadow_point(world,matrices[j],s->vertices[b->v0+k]);
            for(unsigned axis=0;axis<3;axis++) {
                if(world[axis]<low[axis])low[axis]=world[axis];
                if(world[axis]>high[axis])high[axis]=world[axis];
            }
            shadow_point(v[k],view,world);v[k][1]=-v[k][1];v[k][2]=-v[k][2];
        }
        /* All finite endpoints use the same translation. Monotonic float
           addition lets us expand the extrema once, rather than testing
           both ends with four libm min/max calls per coordinate/vertex. */
        float center[3],r2=0;for(unsigned k=0;k<3;k++) {
            if(offset[k]<0)low[k]+=offset[k];else high[k]+=offset[k];
            center[k]=(low[k]+high[k])*.5f;float e=(high[k]-low[k])*.5f;r2+=e*e;
        }
        if(!shadow_sphere(center,sqrtf(r2)+.05f,planes,lengths))continue;
        uint16_t indices[3072];int count=source_shadow_volume(v,b->nv,s->strips+b->i0,b->ni,b->strips,light,length,volume,indices,3072);
        if(count<0)return -2;
        if(!count)continue;
        for(unsigned k=0;k<b->nv*2;k++){volume[k][1]=-volume[k][1];volume[k][2]=-volume[k][2];}
        submit(context,volume,b->nv*2,indices,count);meshes++;
    }return (int)meshes;
}
