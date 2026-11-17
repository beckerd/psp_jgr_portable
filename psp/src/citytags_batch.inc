/* Accumulate only consecutive compatible runs. The source descriptors and
   cache indices are CPU-owned; GE gets a fresh contiguous frame allocation.
   Bounds limit stack use and the GE's 16-bit primitive count. */
#define WALL_BATCH_RUNS 64u
typedef struct {
    const GfoTemplate *mesh;const Spot *spot;const unsigned short *indices;
    unsigned first,triangles,kept,owner;
} WallDrawRun;
typedef struct {
    WallDrawRun runs[WALL_BATCH_RUNS];unsigned count,vertices;
    const unsigned short *image;unsigned width,height,flags,texture;
} WallBatch;
static void wall_batch_flush(WallBatch *batch,const CityTags *tags,GraffitiMaterial *state)
{
    if(!batch->count)return;
    unsigned changed=graffiti_material(state,batch->image,batch->width,batch->height,batch->flags);
    wall_totals[6]+=!!(changed&1);wall_totals[7]+=!!(changed&2);
    CityTagVertex *vertices=sceGuGetMemory(batch->vertices*sizeof *vertices),*out=vertices;
    float matrices[64][16];const GfoTemplate *posed=NULL;
    for(unsigned r=0;r<batch->count;r++) {
        const WallDrawRun *run=batch->runs+r;const Spot *s=run->spot;
        const GfoVertex *src=gfo_vertices(run->mesh);
        GfoProgress p={s->stroke,s->reveal,s->complete,s->started,0};int mode=s->pretag!=0;
        if(!tags->worldspace && posed!=run->mesh){wall_matrices(run->mesh,s,matrices);posed=run->mesh;}
        unsigned count=run->indices ? run->kept:run->triangles;
        int discard=!run->indices && graffiti_zero_alpha_discard(batch->flags);
        for(unsigned tri=0;tri<count;tri++) {
            unsigned first=run->indices ? run->indices[tri]:run->first+tri*3;
            if(discard && !graffiti_triangle_visible(&p,src+first,mode))continue;
            for(unsigned j=first;j<first+3;j++,out++) {
                out->u=src[j].u;out->v=src[j].v;out->colour=gfo_colour(&p,src[j].reveal,mode);
                if(tags->worldspace)memcpy(&out->x,src[j].pos,12);
                else {float pos[3];wall_position(matrices[src[j].bone],src[j].pos,pos);memcpy(&out->x,pos,sizeof pos);}
            }
        }
    }
    {GPU_REPLAY_MATERIAL(REPLAY_MATERIAL_TAG,batch->runs[0].mesh,batch->runs[0].owner,batch->texture,batch->flags);
     ge_submit_aux(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_TRANSFORM_3D,batch->vertices,0,vertices);}
    wall_totals[3]++;wall_cache_totals[5]+=batch->count-1;
    batch->count=batch->vertices=0;
}
static void wall_batch_add(WallBatch *batch,const CityTags *tags,GraffitiMaterial *state,
                           const Tex2dSet *staff,const WallDrawRun *run,unsigned tex,unsigned flags)
{
    unsigned count=run->triangles*3,kept=run->kept*3;
    wall_totals[1]+=run->triangles;wall_totals[2]+=run->kept;
    wall_totals[5]+=(count-kept)*sizeof(CityTagVertex);
    if(!kept){wall_totals[4]++;return;}
    wall_cache_totals[4]++;
    unsigned width=tex || run->mesh->kind>1 ? 256:128;
    unsigned height=tex ? 256:128;
    const unsigned short *image=tex ? tags->mask:tags->art[run->mesh->kind-1];
    if(staff){const Tex2d *card=&staff[3-run->mesh->kind].t[0];image=card->px;width=card->w;height=card->h;}
    if(batch->count && (batch->image!=image || batch->width!=width || batch->height!=height ||
        batch->flags!=flags || batch->count==WALL_BATCH_RUNS || batch->vertices+kept>65535u ||
        JGR_GPU_REPLAY)) /* Replay diagnostics retain the original owner/material identifiers. */
        wall_batch_flush(batch,tags,state);
    if(!batch->count) {
        batch->image=image;batch->width=width;batch->height=height;batch->flags=flags;batch->texture=tex;
    }
    batch->runs[batch->count++]=*run;batch->vertices+=kept;
}
