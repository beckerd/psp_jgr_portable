/* Frozen pre-optimization gameplay geometry path. Output equivalence
 * oracle for culling and animated-volume changes; no original asset data. */
#include "source_shadow.h"
static void reference_shadow_point(float out[3],const float *m,const float in[3])
{for(unsigned k=0;k<3;k++)out[k]=m[k*4]*in[0]+m[k*4+1]*in[1]+m[k*4+2]*in[2]+m[k*4+3];}
static int reference_shadow_sphere(const float c[3],float radius,const float planes[6][4])
{
    if(!planes)return 1;
    for(unsigned i=0;i<6;i++) {
        const float *p=planes[i];float d=p[0]*c[0]+p[1]*c[1]+p[2]*c[2]+p[3];
        float norm=sqrtf(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
        if(d < -radius*norm-.05f)return 0;
    }return 1;
}
unsigned reference_level_shadow_city(const LevelShadow *s,const float view[16],const float planes[6][4],
    LevelShadowVisible visible,void *visibility,LevelShadowSubmit submit,void *context)
{
    if(!s||!s->city||!submit)return 0;
    /* Converter bounds the largest original model. Scratch is reused, never
       kept by the callback or allocated per placement. */
    float transformed[SHADOW_CITY_MAX_VERTICES][3];unsigned drawn=0;
    for(unsigned i=0;i<s->city->placements;i++) {
        const ShadowCityPlacement *p=s->placements+i;const ShadowCityModel *m=s->models+p->model;
        if(visible&&!visible(visibility,p))continue;
        float center[3];reference_shadow_point(center,p->matrix,m->center);
        if(!reference_shadow_sphere(center,m->radius,planes))continue;
        float matrix[16];chars_affine_multiply(matrix,view,p->matrix);
        const float (*v)[3]=(const void *)(s->city_image+m->vertices);
        for(unsigned j=0;j<m->nv;j++)reference_shadow_point(transformed[j],matrix,v[j]);
        submit(context,transformed,m->nv,(const void *)(s->city_image+m->indices),m->ni);drawn++;
    }return drawn;
}
static void reference_shadow_bind(const ShadowPlayerNode *b,CharPose *p)
{p->ev=b->eval;p->keyed=0;memcpy(p->pos,b->position,12);memcpy(p->ang,b->angle,12);memcpy(p->scl,b->scale,12);}
static void reference_shadow_pose_channels(CharPose *p,const CharPose *keys)
{
    if(keys->keyed&1)memcpy(p->pos,keys->pos,12);
    if(keys->keyed&2)memcpy(p->ang,keys->ang,12);
    if(keys->keyed&4)memcpy(p->scl,keys->scl,12);
    p->ev&=~keys->keyed;p->keyed=keys->keyed;
}
int reference_level_shadow_player(const LevelShadow *s,const Chars *bank,unsigned model,const CharPose *prepared,
    int motion,float frame,int motion2,float frame2,float blend,int overlay,float overlay_frame,float overlay_blend,
    const float root[16],const float view[16],const float light_world[3],const float planes[6][4],LevelShadowSubmit submit,void *context)
{
    if(!s||!s->player||!bank||!bank->h||model>=16||model>=bank->h->n_chars||!submit)return 0;
    unsigned first=s->ranges[model][0],n=s->ranges[model][1];const JgcChar *ch=bank->chars+model;
    if(ch->nbones!=n)return -1;
    float matrices[64][16],light[3],length=s->city->extrusion;unsigned meshes=0;
    for(unsigned r=0;r<3;r++)light[r]=(r ? -1.f:1.f)*(view[r*4]*light_world[0]+view[r*4+1]*light_world[1]+view[r*4+2]*light_world[2]);
    for(unsigned j=0;j<n;j++) {
        const ShadowPlayerNode *b=s->nodes+first+j;
        int parent=bank->bones[ch->bone0+j].parent;if(parent>=0)parent-=ch->bone0;
        if(parent!=b->parent)return -1;
        CharPose p;reference_shadow_bind(b,&p);
        if(prepared)reference_shadow_pose_channels(&p,prepared+j);
        else {
            if((unsigned)motion<ch->nmotions)chars_overlay_pose(bank,ch,ch->motion0+motion,frame,j,1,&p);
            if((unsigned)motion2<ch->nmotions) {
                CharPose q;reference_shadow_bind(b,&q);chars_overlay_pose(bank,ch,ch->motion0+motion2,frame2,j,1,&q);
                chars_blend_pose(&p,&q,blend);
            }
        }
        if((unsigned)overlay<ch->nmotions)chars_overlay_pose(bank,ch,ch->motion0+overlay,overlay_frame,j,overlay_blend,&p);
        float local[16];chars_local_matrix(local,p.ev,p.pos,p.ang,p.scl);
        chars_affine_multiply(matrices[j],parent<0?root:matrices[parent],local);
        if(!b->nv)continue;
        /* Include BOTH ends in the bound: an off-screen skater can cast an
           on-screen shadow. No distance LOD or reduced update frequency. */
        float v[32][3],volume[64][3],low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
        for(unsigned k=0;k<b->nv;k++) {
            float world[3];reference_shadow_point(world,matrices[j],s->vertices[b->v0+k]);
            for(unsigned axis=0;axis<3;axis++) {
                float far=world[axis]+light_world[axis]*length;
                low[axis]=fminf(low[axis],fminf(world[axis],far));high[axis]=fmaxf(high[axis],fmaxf(world[axis],far));
            }
            reference_shadow_point(v[k],view,world);v[k][1]=-v[k][1];v[k][2]=-v[k][2];
        }
        float center[3],r2=0;for(unsigned k=0;k<3;k++){center[k]=(low[k]+high[k])*.5f;float e=(high[k]-low[k])*.5f;r2+=e*e;}
        if(!reference_shadow_sphere(center,sqrtf(r2)+.05f,planes))continue;
        uint16_t indices[3072];int count=source_shadow_volume(v,b->nv,s->strips+b->i0,b->ni,b->strips,light,length,volume,indices,3072);
        if(count<0)return -2;
        if(!count)continue;
        for(unsigned k=0;k<b->nv*2;k++){volume[k][1]=-volume[k][1];volume[k][2]=-volume[k][2];}
        submit(context,volume,b->nv*2,indices,count);meshes++;
    }return (int)meshes;
}
