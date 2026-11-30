/* Slot 19 is a single rigid, two-sided quad rotating about its vertical
   axis. The source task advances by whole frames and never changes scale. */
#include "graffiti_soul_draw.h"
static struct {
    struct {unsigned weight;DrawVert v;} vertices[4];
    float rotation[29][4],radius;
    const Chars *bank;
    const JgcBatch *batch;
} soul_mesh __attribute__((aligned(64)));

static void forget_soul(const Chars *c)
{
    if(soul_mesh.bank==c){soul_mesh.bank=NULL;soul_mesh.batch=NULL;}
}

void chars_prepare_soul(const Chars *c)
{
    if(soul_mesh.bank==c)return;
    soul_mesh.bank=c;soul_mesh.batch=NULL;
    if(!c->h || c->h->n_chars<3 || c->vert_stride<28 || c->motion_owner)return;
    const JgcChar *model=c->chars+2;
    if(model->nbones!=1 || model->nmotions!=1)return;
    const JgcBone *bone=c->bones+model->bone0;
    const JgcMotion *motion=c->motions+model->motion0;
    if(bone->parent!=-1 || bone->nbatch!=1 || motion->nframes!=29)return;
    const JgcBatch *b=c->batch+bone->batch0;
    if(b->n_vert!=4 || b->n_idx!=6 || b->flags!=0x159b || b->tex>=c->h->n_tex)return;
    const unsigned short *indices=chars_batch_indices(c,b);
    for(unsigned j=0;j<6;j++)if(indices[j]>=4)return;
    const unsigned char *vertices=chars_batch_vertices(c,b);
    for(unsigned j=0;j<4;j++) {
        const SkinVert *v=(const void *)(vertices+j*c->vert_stride);
        if(v->bone || !isfinite(v->x) || !isfinite(v->y) || !isfinite(v->z))return;
        soul_mesh.vertices[j].weight=128;
        soul_mesh.vertices[j].v=(DrawVert){v->u,v->v,v->color,v->x,v->y,v->z};
    }
    float radius2=0.f;
    for(unsigned f=0;f<motion->nframes;f++) {
        CharPose pose;float m[16];
        chars_sample_pose(c,model,model->motion0,(float)f,0,&pose);
        chars_local_matrix(m,pose.ev,pose.pos,pose.ang,pose.scl);
        if(m[1]!=0 || m[3]!=0 || m[4]!=0 || m[5]!=1 || m[6]!=0 || m[7]!=0 ||
           m[9]!=0 || m[11]!=0)return;
        float *r=soul_mesh.rotation[f];
        /* Multiplication by the identity root in the ordinary pose path
           canonicalizes signed zero before the matrix goes to the GE. */
        r[0]=0.f+m[0];r[1]=0.f+m[2];r[2]=0.f+m[8];r[3]=0.f+m[10];
        for(unsigned j=0;j<4;j++) {
            const DrawVert *v=&soul_mesh.vertices[j].v;
            float x=r[0]*v->x+r[1]*v->z,z=r[2]*v->x+r[3]*v->z;
            float d=x*x+v->y*v->y+z*z;
            if(!isfinite(d))return;
            if(d>radius2)radius2=d;
        }
    }
    soul_mesh.radius=sqrtf(radius2)+.25f;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(soul_mesh.vertices,sizeof soul_mesh.vertices);
#endif
    soul_mesh.batch=b;
}

static int soul_in_frustum(const float p[3],const float planes[6][4])
{
    /* Planes are normalized by the current gameplay camera. Include GE
       matrix truncation at large world coordinates and retain edge pixels. */
    float radius=soul_mesh.radius+(fabsf(p[0])+fabsf(p[1])+fabsf(p[2]))*0x1p-14f;
    for(unsigned i=0;i<6;i++) {
        const float *q=planes[i];
        if(q[0]*p[0]+q[1]*p[1]+q[2]*p[2]+q[3] < -radius)return 0;
    }
    return 1;
}

void chars_draw_souls(Chars *c,const Graffiti *g,const float planes[6][4],const ObjectView *view)
{
    if(!g->nsouls || !c->h)return;
    const JgcBatch *b=soul_mesh.bank==c ? soul_mesh.batch:NULL;
    int fast=CHAR_GE_SKINNING && b && !material_sort_forward && !material_planes && !background_planes &&
        !recovery_active && !hud_normal_light && hud_reciprocal_scale==1.f && hud_depth_shift==0.f;
    MaterialPassState state;int begun=0;
    for(unsigned i=0;i<g->nsouls;i++) {
        const GraffitiSoul *s=g->souls+i;
        const float *p=s->position;
        if(!s->active || !object_pickup_visible(view,p[0],p[1],p[2]))continue;
        if(b && planes && !soul_in_frustum(p,planes))continue;
        if(!fast || s->frame>=29) {
            if(begun){material_pass_end(&state);begun=0;}
            float root[16];m_ident(root);root[3]=p[0];root[7]=p[1];root[11]=p[2];
            chars_draw_effect(c,2,root,s->frame,1.f);
            continue;
        }
        if(!begun) {
            material_pass_begin(&state,NULL);begun=1;
            material_batch_state(&state,c,b,NULL,1,0);
        }
        const float *r=soul_mesh.rotation[s->frame];
        const float world[16]={r[0],0,r[1],p[0],0,1,0,p[1],r[2],0,r[3],p[2],0,0,0,1};
        ge_submit_bone(0,world);bone_uploads++;
        ge_submit_draw(GU_TRIANGLES,VFMT|GU_WEIGHT_8BIT|GU_WEIGHTS(1),6,
                       chars_batch_indices(c,b),soul_mesh.vertices);
        c->drawn_tris+=2;ge_skin_batches++;ge_skin_vertices+=4;
        weighted_vertices+=4;if(max_weights<1)max_weights=1;
    }
    if(begun)material_pass_end(&state);
}
