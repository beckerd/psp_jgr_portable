#include "grind_static.h"
#include "grind_work.h"
#if JGR_DIAGNOSTICS || (JGR_GRIND_FOCUS && JGR_FPS_LOGGING)
#define GRIND_STAT(statement) do {statement;} while(0)
static unsigned grind_me_work[8];
void grind_static_me_totals(unsigned out[8]){memcpy(out,grind_me_work,sizeof grind_me_work);}
#else
#define GRIND_STAT(statement) ((void)0)
void grind_static_me_totals(unsigned out[8]){memset(out,0,8*sizeof *out);}
#endif
/* The stage normal light is constant in all sectors. Cache each lift
   separately because the two placements have opposite rotations. */
/* Enclose the transformed owner boxes of the actual six-bone lift. Key the
   result to the same hierarchy generation as the material renderer. A held
   cabin reuses this box even as the camera turns. */
static void grind_lift_world_box(const JgcChar *ch,const CharMaterialBounds *boxes,const CharMaterialInstance *p,
                                 CharBindBound *out)
{
    CharBindBound bound={.low={INFINITY,INFINITY,INFINITY},.high={-INFINITY,-INFINITY,-INFINITY}};
    out->valid=0;
    for(unsigned i=0;i<ch->nbones;i++) {
        const CharMaterialBounds *local=boxes+ch->bone0+i;
        if(local->extent[0]<0)continue;
        for(unsigned axis=0;axis<3;axis++) {
            const float *r=p->matrices[i]+4*axis;
            float center=r[3],extent=0.f,magnitude=fabsf(r[3]);
            for(unsigned k=0;k<3;k++){
                float v=r[k]*local->center[k];
                center+=v;extent+=fabsf(r[k])*local->extent[k];magnitude+=fabsf(v);
            }
            extent+=.05f+(magnitude+extent)*2e-5f;
            float low=center-extent,high=center+extent;
            if(!isfinite(low) || !isfinite(high))return;
            if(low<bound.low[axis])bound.low[axis]=low;
            if(high>bound.high[axis])bound.high[axis]=high;
        }
    }
    bound.valid=bound.low[0]<=bound.high[0];*out=bound;
}
int grind_lift_pose_visible(Chars *c,unsigned model,const float *root,const CharPose *pose,unsigned revision,
                            CharMaterialInstance *instance,const CharMaterialBounds *boxes,GrindLiftBounds *bounds)
{
    if(!instance || !world_planes || !boxes)return 1;
    if(instance->valid && memcmp(instance->root,root,64))forget_material_cache(c);
    const JgcChar *ch=c->chars+model;
    chars_material_instance_scope(instance,revision);
    CharMaterialInstance *prepared=material_instance_prepare(c,model,root,pose,ch->nmotions?(int)ch->motion0:-1,0.f);
    chars_material_instance_scope(NULL,0);
    if(!prepared)return 1;
    if(bounds->hierarchy!=prepared->work[0]) {
        grind_lift_world_box(ch,boxes,prepared,&bounds->box);bounds->hierarchy=prepared->work[0];
    }
    return chars_bind_bound_visible(&bounds->box,world_planes,0);
}
void grind_lift_draw_cached(Chars *c,unsigned model,const float *root,const CharPose *pose,unsigned revision,
                            CharMaterialInstance *instance,const CharLight *light,int pass,const float planes[6][4])
{
    const void *saved_instance=material_cache_instance;unsigned saved_revision=material_cache_revision;
    const CharLight *saved_normal=scene_light[0],*saved_cel=scene_light[1];
    int saved_lift=material_cache_lift;
    chars_scene_lighting(light,NULL);
    if(instance) {
        if(instance->valid && memcmp(instance->root,root,64))forget_material_cache(c);
        material_cache_lift=1;
    }
    chars_material_cache_scope(instance,revision);
    chars_draw_material_pose_clipped(c,model,root,pose,pass,planes);
    material_cache_lift=saved_lift;chars_material_cache_scope(saved_instance,saved_revision);
    chars_scene_lighting(saved_normal,saved_cel);
}
typedef struct {SkinVert vertex;float normal[3];} GrindStaticSource;
typedef struct {unsigned model,pass[3],update,count,frame;float center[3],extent[3];} GrindStaticSlot;
typedef struct {JgcBatch batch;float center[3],extent[3];} GrindStaticDraw;
typedef struct {unsigned batch,vertex;} GrindStaticUpdate;
typedef struct {
    unsigned magic,version,bytes,binding,checksum,slots,draws,updates,vertices,indices,sources,batches;
    unsigned slot_offset,draw_offset,update_offset,vertex_offset,index_offset,source_offset,map_offset;
} GrindStaticHeader;
struct GrindStatic {void *image;GrindStaticHeader *h;GrindStaticSlot *slots;GrindStaticDraw *draws;
    GrindStaticUpdate *updates;DrawVert *vertices;unsigned short *indices;unsigned updates_done,vertices_done;
    JgcTex *textures;unsigned texture_count,wall_panels_recessed;
    unsigned bones[62][2],work[62];};
unsigned grind_static_hash(unsigned h,const void *data,unsigned size)
{const unsigned char *p=data;for(unsigned i=0;i<size;i++)h=(h^p[i])*16777619u;return h;}
unsigned grind_static_source_hash(const Chars *c,unsigned h)
{
    if(!c->verts && !c->geometry_pages)return 0;
    if(c->geometry_pages){
        /* Under fragmentation vertices and indices live in separate
           per-batch pages. Fingerprint the actual live draw streams. */
        h=grind_static_hash(h,c->base,c->h->off_verts);
        for(unsigned i=0;i<c->h->n_batches;i++){
            const JgcBatch *b=c->batch+i;
            h=grind_static_hash(h,chars_batch_vertices(c,b),b->n_vert*c->vert_stride);
            h=grind_static_hash(h,chars_batch_indices(c,b),b->n_idx*2u);
        }
        h=grind_static_hash(h,c->tex,c->h->n_tex*sizeof *c->tex);
        return grind_static_hash(h,c->motion_data,c->h->off_pix-c->h->off_motions);
    }
    const unsigned at[5]={0,c->h->off_verts,c->h->off_idx,c->h->off_motions,c->h->off_pix};
    for(unsigned i=0;i<4;i++)h=grind_static_hash(h,chars_data(c,at[i]),at[i+1]-at[i]);
    return h;
}
/* Each listed (model, texture) covers a shallow, same-facing opaque
   backing across all its placements and supported animation frames.
   Three near LODs need extra depth priority at oblique angles. */
static unsigned grind_sign_depth_tag(unsigned model,unsigned tex)
{
    switch(model){
    case 0: case 1: case 2: case 3: case 25: case 26:
        return tex==14 ? MATERIAL_DECAL:0;
    case 4: case 5:
        return tex==13 ? MATERIAL_DECAL:0;
    case 6: case 7:
        if(tex==13 || tex==22 || tex==28 || tex==30)
            return model==6 ? MATERIAL_CLOSE_DECAL:MATERIAL_DECAL;
        return 0;
    case 10:
        return tex==33 ? MATERIAL_CLOSE_DECAL:0;
    case 11: case 13: case 14: case 15: case 16:
        return tex==33 ? MATERIAL_DECAL:0;
    case 19: case 20:
        return tex==17 ? MATERIAL_DECAL:0;
    case 31: case 32:
        return tex==22 || tex==33 ? MATERIAL_DECAL:0;
    case 37:
        return tex==22 ? MATERIAL_CLOSE_DECAL:0;
    case 38:
        return tex==22 ? MATERIAL_DECAL:0;
    default: return 0;
    }
}
/* These two highlight quads are congruent with the same rigid backing.
   Their four corners occur in the same order. Giving all three the exact
   same XYZ removes GE depth interpolation differences at grazing angles. */
static const struct {unsigned short slot,art,backing;} grind_sign_panels[]={
    {4,700,646}, {5,851,814}, {20,3519,3465}, {21,3670,3633},
    {26,4196,4142}, {27,4347,4310}, {50,7018,6964}, {51,7169,7132}
};
static void grind_sign_source_panels(Chars *c,unsigned removed_vertices)
{
    static const unsigned short starts[][3]={{1466,1500,1504},{1634,1659,1663}};
    for(unsigned i=0;i<2;i++){
        unsigned char *corners[3]={0};
        for(unsigned b=0;b<c->h->n_batches;b++){
            const JgcBatch *batch=c->batch+b;
            for(unsigned j=0;j<3;j++){
                unsigned first=starts[i][j]-removed_vertices;
                if(first>=batch->vert_off && first-batch->vert_off+4<=batch->n_vert)
                    corners[j]=chars_batch_vertices(c,batch)+(first-batch->vert_off)*c->vert_stride;
            }
        }
        if(!corners[0] || !corners[1] || !corners[2])continue;
        for(unsigned j=1;j<3;j++){
            for(unsigned k=0;k<4;k++){
                SkinVert *v=(void *)(corners[j]+k*c->vert_stride);
                const SkinVert *back=(const void *)(corners[0]+k*c->vert_stride);
                memcpy(&v->x,&back->x,3*sizeof(float));v->bone=back->bone;
            }
            sceKernelDcacheWritebackRange(corners[j],4*c->vert_stride);
        }
    }
}
static void grind_sign_refresh_owners(Chars *c)
{
    /* The backing owner already encloses these exact points. Its saved
       radius remains conservative. Membership must reflect the new owner
       even if the subsequent optional material merge cannot allocate. */
    if(c->batch_owner_offsets){
        owner_storage_bytes-=c->batch_owner_bytes;free(c->batch_owner_offsets);
        c->batch_owner_offsets=NULL;c->batch_owner_bytes=0;prepare_batch_owners(c);
    }
}
static void grind_sign_world_panels(GrindStatic *p,int compact)
{
    for(unsigned i=0;i<sizeof grind_sign_panels/sizeof *grind_sign_panels;i++){
        unsigned art=grind_sign_panels[i].art,back=grind_sign_panels[i].backing;
        const GrindStaticSlot *slot=p->slots+grind_sign_panels[i].slot;
        if(compact){
            /* Compact UV-only slots have no far vertices. These two
               corner groups remain at their original slot-local offsets. */
            unsigned begin=p->draws[slot->pass[0]].batch.vert_off;
            int far=grind_sign_panels[i].slot&1;
            art=begin+(far?89:174);back=begin+(far?52:120);
        }
        for(unsigned k=0;k<8;k++)
            memcpy(&p->vertices[art+k].x,&p->vertices[back+k%4].x,3*sizeof(float));
        sceKernelDcacheWritebackRange(p->vertices+art,8*sizeof *p->vertices);
        /* The slot already includes the backing. Expand just the draw
           bounds that contain the shifted corners (maximum shift .059). */
        for(unsigned j=slot->pass[1];j<slot->pass[2];j++){
            GrindStaticDraw *d=p->draws+j;
            unsigned start=d->batch.vert_off,end=start+d->batch.n_vert;
            for(unsigned k=art;k<art+8;k++)if(k>=start && k<end)
                for(unsigned a=0;a<3;a++)d->extent[a]=fmaxf(d->extent[a],fabsf((&p->vertices[k].x)[a]-d->center[a])+.001f);
        }
    }
}
/* Two quads of the type-21 far sign are affixed behind the exterior wall.
   All four triangles are covered by both city LODs. Give their existing
   recess another 1.5 model units so the GE resolves the wall in front.
   Keep the art drawable when only the sign's task is visible. */
static void grind_sign_recess_source(Chars *c,const JgcBatch *b,unsigned removed_vertices)
{
    unsigned first=b->vert_off+removed_vertices;
    if(b->n_vert!=4 || (first!=2879 && first!=2995))return;
    unsigned char *v=chars_batch_vertices(c,b);
    /* The two authored planes are near x=5 and x=0. Retain each corner's
       original rounding, and leave an already recessed bank alone. */
    if(((SkinVert *)v)->x < (first==2879 ? 4.25f:-.75f))return;
    for(unsigned i=0;i<4;i++)((SkinVert *)(v+i*c->vert_stride))->x-=1.5f;
    sceKernelDcacheWritebackRange(v,4*c->vert_stride);
}
static void grind_sign_recess_world(GrindStatic *p,int compact)
{
    if(p->wall_panels_recessed)return;
    GrindStaticSlot *slot=p->slots+17;
    static const unsigned starts[]={2533,2557};
    for(unsigned j=0;j<2;j++){
        unsigned first=compact ? p->draws[slot->pass[0]].batch.vert_off+(j?124:100):starts[j];
        for(unsigned i=first;i<first+4;i++){
            DrawVert *v=p->vertices+i;
            /* The baked placement's static transform of local (-1.5,0,0). */
            v->x-=1.2772522f;v->z-=.3661499f;
            for(unsigned axis=0;axis<3;axis++)
                slot->extent[axis]=fmaxf(slot->extent[axis],fabsf((&v->x)[axis]-slot->center[axis])+.001f);
            for(unsigned k=slot->pass[1];k<slot->pass[2];k++){
                GrindStaticDraw *draw=p->draws+k;
                if(i<draw->batch.vert_off || i-draw->batch.vert_off>=draw->batch.n_vert)continue;
                for(unsigned axis=0;axis<3;axis++)
                    draw->extent[axis]=fmaxf(draw->extent[axis],fabsf((&v->x)[axis]-draw->center[axis])+.001f);
            }
        }
        sceKernelDcacheWritebackRange(p->vertices+first,4*sizeof *p->vertices);
    }
    p->wall_panels_recessed=1;
}
static void grind_sign_prepare_ticker(Chars *c,unsigned model)
{
    /* The type-19 ticker uses 0c9f1c -> 235a5e. Its eight type-42
       meshes go through 256a4c, which copies the packed vertex color
       and transforms normals only for environment UVs. The legacy JGC
       marks these meshes as cel-lit, which paints the ribbons black. */
    const JgcChar *ch=c->chars+model;
    unsigned first=c->bones[ch->bone0+1].batch0;
    if(c->batch[first].tex!=10)return;
    JgcBatch source[8];
    CharBatchGeometry pages[8];
    memcpy(source,c->batch+first,sizeof source);
    if(c->geometry)memcpy(pages,c->geometry+first,sizeof pages);
    /* The curved strips form two one-sided sandwiches. The PVR resolves
       the colored backing (34), scrolling lettering (10), then outer
       reflection (35) in depth order. PSP blends in submission order.
       Reorder only their descriptors; vertices retain their bone IDs. */
    static const unsigned char back_to_front[]={3,5,6,7,0,1,2,4};
    for(unsigned i=0;i<8;i++){
        unsigned src=back_to_front[i];
        c->batch[first+i]=source[src];
        c->batch[first+i].flags&=~(3u<<12);
        if(c->geometry)c->geometry[first+i]=pages[src];
    }
}
/* These flat graphics switch by crossing an opaque panel on local Z.
   At each integer sign tick, encode the source front/back decision in
   scale. Their X/Y stays fixed, even at the skyline. */
static void grind_sign_resolve_art(Chars *c,JgcBone *bone,JgcChan *channel,float visible_pos[3],int shared,
                                   float backing,int positive_front)
{
    float (*keys)[3]=(void *)chars_data(c,c->h->off_keys+channel->off_pos);
    if(!shared){
        for(unsigned k=0;k<channel->npos;k++){
            if(positive_front ? keys[k][2]>backing:keys[k][2]<backing){
                memcpy(visible_pos,keys[k],3*sizeof(float));
                memcpy(keys[k],bone->scl,3*sizeof(float));
            }else memset(keys[k],0,3*sizeof(float));
        }
        sceKernelDcacheWritebackRange(keys,channel->npos*sizeof *keys);
    }
    memcpy(bone->pos,visible_pos,3*sizeof(float));
    bone->ev&=~1u;
    channel->off_scl=channel->off_pos;channel->nscl=channel->npos;
    channel->off_pos=channel->npos=0;
}

/* The moving wipe is a tilted quad passing through a flat backing. Scale
   the tiny normal separation about that backing so their intersection
   remains in place. Fully exposed or concealed frames need a small GE
   margin at the far edge, too. Only these three interior quads move. */
static float grind_sign_wipe_depth(float z,float lo,float hi,float backing,float scale)
{
    float out=backing+(z-backing)*scale;
    if(z+hi<backing)return fminf(out,backing-2.5f-hi*scale);
    if(z+lo>backing)return fmaxf(out,backing+2.5f-lo*scale);
    return out;
}
static void grind_sign_resolve_wipe(Chars *c,JgcBone *bone,const JgcChan *channel,
                                    unsigned index,int shared)
{
    JgcBatch *batch=c->batch+bone->batch0;
    float backing=index==7 ? .955f:.4295f,scale=index==7 ? 32.f:192.f;
    unsigned char *vertices=chars_batch_vertices(c,batch);
    float lo=INFINITY,hi=-INFINITY;
    for(unsigned k=0;k<batch->n_vert;k++){
        SkinVert *v=(void *)(vertices+k*c->vert_stride);
        lo=fminf(lo,v->z);hi=fmaxf(hi,v->z);v->z*=scale;
    }
    bone->pos[2]=grind_sign_wipe_depth(bone->pos[2],lo,hi,backing,scale);
    if(!shared){
        float (*keys)[3]=(void *)chars_data(c,c->h->off_keys+channel->off_pos);
        for(unsigned k=0;k<channel->npos;k++)
            keys[k][2]=grind_sign_wipe_depth(keys[k][2],lo,hi,backing,scale);
        sceKernelDcacheWritebackRange(keys,channel->npos*sizeof *keys);
    }
    /* Paint over the backing without leaving biased depth for nearby
       actors or for graphics higher up the face of the same sign. */
    batch->flags|=1;
    if(c->render_radius)c->render_radius[bone-c->bones]+=fmaxf(fabsf(lo),fabsf(hi))*(scale-1.f);
}
static void grind_sign_paint_order(Chars *c,const JgcChar *ch,const unsigned char *slots,const unsigned char *order,unsigned n)
{
    JgcBatch saved[9];CharBatchGeometry pages[9];
    for(unsigned i=0;i<n;i++){
        unsigned from=c->bones[ch->bone0+order[i]].batch0;
        saved[i]=c->batch[from];
        if(c->geometry)pages[i]=c->geometry[from];
    }
    for(unsigned i=0;i<n;i++){
        unsigned dest=c->bones[ch->bone0+slots[i]].batch0;
        c->batch[dest]=saved[i];
        if(c->geometry)c->geometry[dest]=pages[i];
    }
}
static void grind_sign_prepare_billboard(Chars *c,unsigned first)
{
    static const unsigned char upper_slots[]={2,7},upper[]={7,2};
    static const unsigned char screen_slots[]={15,16,17,18,19,20,21,22,23};
    static const unsigned char screen[]={19,20,17,23,15,16,21,22,18};
    const JgcChar *ch=c->chars+first;
    JgcChan *channels[2];
    for(unsigned lod=0;lod<2;lod++)
        channels[lod]=(void *)chars_data(c,c->motions[ch[lod].motion0].chan0);
    if(channels[0][15].npos!=260 || channels[1][15].npos!=260)return;
    for(unsigned i=2;i<24;i++){
        int art=(i>=15 && i<=17) || (i>=21 && i<=23);
        int wipe=i==19 || i==20;
        float visible_pos[3]={0};
        int common=channels[0][i].off_pos==channels[1][i].off_pos;
        for(unsigned lod=0;lod<2;lod++){
            JgcBone *bone=c->bones+ch[lod].bone0+i;
            if(art)grind_sign_resolve_art(c,bone,channels[lod]+i,visible_pos,lod && common,.4295f,0);
            if(wipe)grind_sign_resolve_wipe(c,bone,channels[lod]+i,i,lod && common);
            if(art || i==2 || i==9 || i==18)c->batch[bone->batch0].flags|=MATERIAL_CLOSE_DECAL;
        }
    }
    /* The two bright disks have identical phase and scale. Reuse their
       common scale track and spend the released storage on the distant
       logo's depth motion. At arm's length its source plane is already
       resolvable, and stays behind its surrounding frame. */
    JgcChan *far_logo=channels[1]+7;
    for(unsigned lod=0;lod<2;lod++){
        JgcChan *disk=channels[lod]+16;
        if(lod){
            unsigned spare=disk->off_scl;
            unsigned bytes=far_logo->npos*3*sizeof(float);
            unsigned char *keys=chars_data(c,c->h->off_keys);
            memcpy(keys+spare,keys+far_logo->off_pos,bytes);
            far_logo->off_pos=spare;
        }
        disk->off_scl=channels[lod][15].off_scl;
    }
    c->batch[c->bones[ch[0].bone0+7].batch0].flags|=1;
    grind_sign_resolve_wipe(c,c->bones+ch[1].bone0+7,far_logo,7,0);
    for(unsigned lod=0;lod<2;lod++){
        grind_sign_paint_order(c,ch+lod,upper_slots,upper,sizeof upper);
        grind_sign_paint_order(c,ch+lod,screen_slots,screen,sizeof screen);
        if(c->motion_radius)c->motion_radius[first+lod]+=12.f;
        sceKernelDcacheWritebackRange(channels[lod],24*sizeof(JgcChan));
        sceKernelDcacheWritebackRange(c->bones+ch[lod].bone0,24*sizeof(JgcBone));
    }
}

/* The Rokkaku/Digital tower (type 23) selects whole pieces of artwork by
   moving them a fraction of a unit through their panel. The PVR can order
   them there. At street distances several sheets share one GE depth value.
   Resolve the author's choices in the existing position-key storage. Keep
   the original animated scale, including the blue wipe and moving bars. */
static void grind_sign_prepare_rokkaku(Chars *c,unsigned first)
{
    static const unsigned char layers[]={5,6,7,13,14,15,16,17,18,19,20,21,24,25,29};
    static const unsigned char foreground[]={5,6,7,12,13,14,15,16,17,18,19,22,23,26,27,28,29};
    enum {FRAMES=240, LAYERS=sizeof layers};
    const JgcChar *ch=c->chars+first;
    JgcChan *channels[2];
    unsigned visible[2][FRAMES]={0};
    struct {unsigned offset;float pos[3];} converted[2*LAYERS];
    unsigned count=0;
    unsigned char *keys=chars_data(c,c->h->off_keys);
    for(unsigned lod=0;lod<2;lod++){
        const JgcMotion *motion=c->motions+ch[lod].motion0;
        if(ch[lod].nbones!=30 || motion->nframes!=FRAMES)return;
        JgcChan *chan=channels[lod]=(void *)chars_data(c,motion->chan0);
        const JgcBone *bones=c->bones+ch[lod].bone0;
        const JgcBatch *screen=c->batch+bones[4].batch0,*wipe=c->batch+bones[7].batch0;
        if(screen->tex!=17 || screen->n_vert!=4 || wipe->tex!=17 || wipe->n_vert!=8 ||
           chan[4].npos!=FRAMES || chan[12].npos!=FRAMES)return;
        for(unsigned j=0;j<LAYERS;j++){
            unsigned i=layers[j],ref=4,moving=i;
            if(chan[i].npos!=FRAMES || chan[i].nscl!=FRAMES)return;
            float front=0;
            if(i>=13 && i<=19){ref=12;front=5.f*bones[12].scl[2];}
            if(i==20 || i==21){ref=i;moving=i+4;}
            if(i==24 || i==25)ref=i-4;
            const float (*a)[3]=(const void *)(keys+chan[moving].off_pos);
            const float (*b)[3]=(const void *)(keys+chan[ref].off_pos);
            for(unsigned f=0;f<FRAMES;f++){
                int ahead=a[f][2]>b[f][2]+front;
                if((i==20 || i==21) ? !ahead:ahead)visible[lod][f]|=1u<<i;
            }
        }
    }
    for(unsigned lod=0;lod<2;lod++){
        JgcBone *bones=c->bones+ch[lod].bone0;
        for(unsigned j=0;j<LAYERS;j++){
            unsigned i=layers[j];
            JgcChan *chan=channels[lod]+i;
            unsigned n=0;
            while(n<count && converted[n].offset!=chan->off_pos)n++;
            if(n==count){
                /* Source packs can share a track across LODs and across
                   the last three letters. Convert each key array once. */
                float (*pos)[3]=(void *)(keys+chan->off_pos);
                const float (*scale)[3]=(const void *)(keys+chan->off_scl);
                converted[n].offset=chan->off_pos;count++;
                memcpy(converted[n].pos,bones[i].pos,sizeof bones[i].pos);
                for(unsigned f=0;f<FRAMES;f++){
                    if(visible[lod][f]&(1u<<i)){
                        memcpy(converted[n].pos,pos[f],sizeof pos[f]);
                        memcpy(pos[f],scale[f],sizeof pos[f]);
                    }else memset(pos[f],0,sizeof pos[f]);
                }
                sceKernelDcacheWritebackRange(pos,FRAMES*sizeof *pos);
            }
            memcpy(bones[i].pos,converted[n].pos,sizeof bones[i].pos);
            bones[i].ev&=~1u;
            chan->off_scl=chan->off_pos;chan->nscl=chan->npos;chan->off_pos=chan->npos=0;
        }
        for(unsigned j=0;j<sizeof foreground;j++){
            unsigned i=foreground[j];
            JgcBatch *b=c->batch+bones[i].batch0;
            b->flags|=1|MATERIAL_CLOSE_DECAL;
            /* The alternating frame and color wipe were opaque on PVR.
               Replace the destination color, without leaving biased depth. */
            if(i<=7)b->flags=(b->flags&~((7u<<5)|(7u<<8)))|(1u<<5);
        }
        if(lod){
            /* The distant scanline screen occupies only tens of PSP pixels.
               Keep the pattern below Nyquist; preserve the full fifty
               authored repetitions at the near LOD. Both sheets share UVs. */
            for(unsigned i=4;i<=7;i+=3){
                JgcBatch *b=c->batch+bones[i].batch0;
                unsigned char *v=chars_batch_vertices(c,b);
                for(unsigned k=0;k<b->n_vert;k++){
                    SkinVert *vertex=(void *)(v+k*c->vert_stride);
                    vertex->v=1.f+(vertex->v-1.f)*.18f;
                }
                sceKernelDcacheWritebackRange(v,b->n_vert*c->vert_stride);
            }
        }
        sceKernelDcacheWritebackRange(bones,30*sizeof *bones);
        sceKernelDcacheWritebackRange(channels[lod],30*sizeof(JgcChan));
    }
}

/* This 8x8 LED sheet repeats sixty times across the white billboard. The
   source has no lower levels. Keep its eight original rows for close views
   and let the GE average them when multiple rows fall into one pixel. */
static void grind_sign_prepare_led_texture(Chars *c)
{
    JgcTex *t=c->tex+17;
    if(t->w!=16 || t->h!=8 || t->mip_layout || t->off_pix-t->off_clut!=1024)return;
    unsigned char *palette=chars_texture_address(c,t,t->off_clut);
    const unsigned char *indices=chars_texture_address(c,t,t->off_pix);
    unsigned char rows[8][3];
    for(unsigned y=0;y<8;y++) {
        /* One 16-byte-wide swizzle block per padded row. Both halves
           and all eight original texels in each row are equivalent. */
        unsigned index=indices[y*16];
        memcpy(rows[y],palette+4*index,3);
        for(unsigned x=0;x<16;x++)
            if(memcmp(palette+4*indices[y*16+x],palette+4*index,4))return;
        if(palette[4*index+3]!=255)return;
    }
    /* Four native-colour GE blocks (512 bytes) fit in the old palette. */
    uint16_t *pixels=(uint16_t *)palette;
    for(unsigned w=8;w;w>>=1) {
        for(unsigned y=0;y<8;y++) {
            const unsigned char *rgb=rows[y%w];
            uint16_t color=(rgb[0]>>3)|((rgb[1]>>2)<<5)|((rgb[2]>>3)<<11);
            for(unsigned x=0;x<8;x++)*pixels++=color;
        }
        for(unsigned y=0;y<w/2;y++)for(unsigned k=0;k<3;k++)
            rows[y][k]=(rows[y*2][k]+rows[y*2+1][k]+1)/2;
    }
    t->w=8;t->off_pix=t->off_clut;t->mip_layout=(MODEL_MIP_5650<<4)|3;
    sceKernelDcacheWritebackRange(palette,512);
}
/* GRIND SQUARE has eight red tiles and a bright title layer. The two
   neighbouring vertical displays switch palettes and illustrations the
   same way. Their planes are just 0.01 to 0.13 units apart. Paint the
   active layers in authored order over the depth-writing housing. */
static void grind_sign_prepare_panels(Chars *c,unsigned first,const unsigned char *layers,unsigned count,
                                      unsigned backing,unsigned overlay0,unsigned overlay_end)
{
    const JgcChar *ch=c->chars+first;
    JgcChan *channels[2];
    for(unsigned lod=0;lod<2;lod++)
        channels[lod]=(void *)chars_data(c,c->motions[ch[lod].motion0].chan0);
    for(unsigned k=0;k<count;k++){
        unsigned i=layers[k];
        int shared=channels[0][i].off_pos==channels[1][i].off_pos;
        float front[3]={0};
        for(unsigned lod=0;lod<2;lod++){
            JgcBone *bones=c->bones+ch[lod].bone0;
            grind_sign_resolve_art(c,bones+i,channels[lod]+i,front,lod && shared,bones[backing].pos[2],1);
            c->batch[bones[i].batch0].flags|=1|MATERIAL_DECAL;
        }
    }
    for(unsigned lod=0;lod<2;lod++){
        JgcBone *bones=c->bones+ch[lod].bone0;
        for(unsigned i=overlay0;i<overlay_end;i++)c->batch[bones[i].batch0].flags|=MATERIAL_DECAL;
        sceKernelDcacheWritebackRange(channels[lod],ch[lod].nbones*sizeof *channels[lod]);
        sceKernelDcacheWritebackRange(bones,ch[lod].nbones*sizeof *bones);
    }
}
/* The GRIND SQUARE lettering occupies 307x175 texels but can be only
   40 pixels wide in the far model. A 6:1 area filter fits in the atlas
   region (8,202)..(60,232), outside every source triangle's UV footprint
   including its bilinear border. Only far lettering samples this copy. */
static void grind_sign_prepare_far_title(Chars *c,unsigned square,unsigned vertical)
{
    enum { src_x=201,src_y=332,dst_x=8,dst_y=202,width=53,height=31,step=6 };
    JgcTex *t=c->tex+11;
    if(t->w!=512 || t->h!=512 || t->mip_layout || t->off_pix-t->off_clut!=1024)return;
    const unsigned char *palette=chars_texture_address(c,t,t->off_clut);
    unsigned char *pixels=chars_texture_address(c,t,t->off_pix);
    unsigned wrap=char_model_wrap(c,11);
    for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++){
        unsigned sum[4]={0};
        for(unsigned dy=0;dy<step;dy++)for(unsigned dx=0;dx<step;dx++){
            unsigned sx=src_x+x*step+dx,sy=src_y+y*step+dy;
            if(sx>=512)sx=wrap&CHAR_CLAMP_U ? 511:sx-512;
            if(sy>=512)sy=wrap&CHAR_CLAMP_V ? 511:sy-512;
            const unsigned char *p=palette+4*pixels[lod_swizzled(sx,sy,512)];
            for(unsigned k=0;k<3;k++)sum[k]+=p[k]*p[3];
            sum[3]+=p[3];
        }
        pixels[lod_swizzled(dst_x+x,dst_y+y,512)]=lod_palette_index(palette,sum,step*step);
    }
    unsigned start=lod_swizzled(dst_x,dst_y,512),end=lod_swizzled(dst_x+width-1,dst_y+height-1,512);
    sceKernelDcacheWritebackRange(pixels+start,end+1-start);
    const unsigned owners[]={c->chars[square].bone0+27,c->chars[square].bone0+28,c->chars[vertical].bone0+18};
    for(unsigned i=0;i<3;i++){
        const JgcBatch *batch=c->batch+c->bones[owners[i]].batch0;
        unsigned char *vertices=chars_batch_vertices(c,batch);
        for(unsigned j=0;j<batch->n_vert;j++){
            SkinVert *v=(void *)(vertices+j*c->vert_stride);
            v->u=(dst_x+(v->u*512.f-src_x)/step)/512.f;
            v->v=(dst_y+(v->v*512.f-src_y)/step)/512.f;
        }
    }
}
void grind_signs_mark_depth(Chars *c,GrindStatic *p,unsigned binding)
{
    /* Current source bindings hash only model bytes. Legacy cache bindings
       also include placement matrices, which depend on the sine table. */
    /* Each JGC texture layout has contiguous and paged fingerprints. */
    int compact_source=binding==0x12674337u || binding==0xa2914cebu;
    int compact=compact_source || binding==0xb0356a13u || binding==0x8b340c0fu;
    int source=compact_source || binding==0x8822c78fu || binding==0x541a52efu ||
               binding==0x2faf0428u || binding==0xa676e048u;
    if(!compact && !source && binding!=0x2277854fu && binding!=0xb5fbe70fu){
        if(!p && c->geometry)grind_sign_refresh_owners(c);
        return;
    }
    if(!p && source) {
        grind_sign_prepare_ticker(c,compact ? 10:12);
        grind_sign_prepare_led_texture(c);
        grind_sign_prepare_billboard(c,compact ? 1:2);
        static const unsigned char square[]={19,20,21,22,23,24,25,26,28};
        static const unsigned char colors[]={1,2,3,4},pictures[]={11,14,15,17};
        grind_sign_prepare_panels(c,compact ? 19:21,square,sizeof square,1,27,28);
        grind_sign_prepare_panels(c,compact ? 27:29,colors,sizeof colors,12,0,0);
        grind_sign_prepare_panels(c,compact ? 27:29,pictures,sizeof pictures,13,18,21);
        grind_sign_prepare_far_title(c,compact ? 20:22,compact ? 28:30);
    }
    for(unsigned m=0;m<c->h->n_chars;m++){
        /* Compact JGC omits UV-only far rows 1, 9 and 36. Existing audited
           labels and vertices below refer to the original complete bank. */
        unsigned original=compact ? m+(m>=1)+(m>=8)+(m>=34):m;
        const JgcChar *ch=c->chars+m;
        for(unsigned k=0;k<ch->nbones;k++){
            const JgcBone *bone=c->bones+ch->bone0+k;
            for(unsigned j=bone->batch0;j<bone->batch0+bone->nbatch;j++){
                JgcBatch *b=c->batch+j;
                if(b->flags&1)b->flags|=grind_sign_depth_tag(original,b->tex);
                if(!p && original==16)grind_sign_recess_source(c,b,compact ? 104:0);
            }
        }
    }
    if(!p){
        if(source)grind_sign_prepare_rokkaku(c,compact ? 17:19);
        grind_sign_source_panels(c,compact ? 84:0);grind_sign_refresh_owners(c);return;
    }
    /* Atlas page numbers change between preparations. Only the published
       bank below has the audited page-zero foreground layers on models 7 and 14. */
    unsigned checksum=p->h->checksum;
    if(checksum!=0xe68ae4e4u && checksum!=0x32be4103u && checksum!=0xbc086012u &&
       checksum!=0xedad1b00u && checksum!=0x6ea96730u && checksum!=0xd7831b7du && checksum!=0x1e349c7du)return;
    grind_sign_world_panels(p,compact);
    grind_sign_recess_world(p,compact);
    for(unsigned i=0;i<p->h->slots;i++){
        const GrindStaticSlot *slot=p->slots+i;
        if(slot->model==~0u)continue;
        for(unsigned j=slot->pass[1];j<slot->pass[2];j++){
            JgcBatch *b=&p->draws[j].batch;
            unsigned m=slot->model;
            unsigned original=compact ? m+(m>=1)+(m>=8)+(m>=34):m;
            unsigned tag=grind_sign_depth_tag(original,b->tex);
            if(checksum==0xe68ae4e4u && b->tex==0x8000 && (slot->model==7 || slot->model==14))tag=MATERIAL_DECAL;
            b->flags|=tag;
        }
    }
}
static int grind_static_range(unsigned offset,unsigned count,unsigned stride,unsigned bytes)
{return offset>=sizeof(GrindStaticHeader) && !(offset&15) && offset<=bytes && count<=(bytes-offset)/stride;}
static int grind_static_box_valid(const float *center,const float *extent)
{for(unsigned k=0;k<3;k++)if(!isfinite(center[k]) || !isfinite(extent[k]) || extent[k]<0)return 0;return 1;}
unsigned grind_static_bytes(const GrindStatic *p){return p?p->h->bytes:0;}
void grind_static_free(GrindStatic *p)
{if(p){GRIND_STAT(printf("GRIND_STATIC work updates=%u vertices=%u\n",p->updates_done,p->vertices_done));free(p->image);free(p);}}
GrindStatic *grind_static_load(Chars *c,const char *path,unsigned binding)
{
    if(!c || !c->vertex_data || c->geometry || c->vert_stride!=40)return NULL;
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    GrindStaticHeader head;GrindStatic *p=NULL;CharBatchGeometry *geometry=NULL;
    if(fread(&head,1,sizeof head,f)!=sizeof head || head.magic!=0x31505347u || (head.version!=2 && head.version!=3) ||
       head.bytes>2*1024*1024 || head.bytes<sizeof head || (head.bytes&15) || head.binding!=binding || head.slots!=62 ||
       head.batches!=c->h->n_batches || head.sources>c->h->n_verts || head.vertices>20000 || head.indices>60000 ||
       head.draws>4096 || head.updates>4096)goto fail;
#define GSP_RANGE(field,count,type) if(!grind_static_range(head.field,head.count,sizeof(type),head.bytes))goto fail
    GSP_RANGE(slot_offset,slots,GrindStaticSlot);GSP_RANGE(draw_offset,draws,GrindStaticDraw);
    GSP_RANGE(update_offset,updates,GrindStaticUpdate);GSP_RANGE(vertex_offset,vertices,DrawVert);
    GSP_RANGE(index_offset,indices,unsigned short);GSP_RANGE(source_offset,sources,GrindStaticSource);GSP_RANGE(map_offset,batches,unsigned);
#undef GSP_RANGE
    /* Disjoint sections are required: mutable frame/vertex writes cannot
       alias the indices or immutable plans even in a damaged cache. */
    unsigned starts[8]={head.slot_offset,head.draw_offset,head.update_offset,head.vertex_offset,head.index_offset,head.source_offset,head.map_offset,head.bytes};
    unsigned sizes[7]={head.slots*sizeof(GrindStaticSlot),head.draws*sizeof(GrindStaticDraw),head.updates*sizeof(GrindStaticUpdate),head.vertices*sizeof(DrawVert),head.indices*2,head.sources*sizeof(GrindStaticSource),head.batches*4};
    for(unsigned i=0;i<7;i++)if(starts[i]+sizes[i]>starts[i+1])goto fail;
    p=calloc(1,sizeof *p);if(!p)goto fail;p->image=memalign(64,head.bytes);if(!p->image)goto fail;
    memcpy(p->image,&head,sizeof head);
    if(fread((char *)p->image+sizeof head,1,head.bytes-sizeof head,f)!=head.bytes-sizeof head || fgetc(f)!=EOF)goto fail;
    p->h=p->image;p->h->checksum=0;
    if(grind_static_hash(2166136261u,p->image,head.bytes)!=head.checksum)goto fail;
    p->h->checksum=head.checksum;
    if(head.version==3) {
        const unsigned *tail=(const void *)((char *)p->image+head.bytes-16);
        if(tail[0]!=0x31545047u || tail[1]>16 || tail[3]>1 ||
           !grind_static_range(tail[2],tail[1],sizeof(JgcTex),head.bytes-16) ||
           tail[2]<head.map_offset+head.batches*4)goto fail;
        p->textures=(void *)((char *)p->image+tail[2]);p->texture_count=tail[1];
        unsigned end=tail[2]+tail[1]*sizeof(JgcTex);
        for(unsigned i=0;i<p->texture_count;i++) {
            const JgcTex *t=p->textures+i;unsigned bytes=(unsigned)t->w*t->h;
            if(t->mip_layout || t->w<16 || t->w>256 || t->h<8 || t->h>256 || (t->w&(t->w-1)) || (t->h&(t->h-1)) ||
               t->off_clut<end || (t->off_clut&63) || t->off_clut>head.bytes-16 ||
               1024+bytes>head.bytes-16-t->off_clut || t->off_pix!=t->off_clut+1024)goto fail;
            end=t->off_pix+bytes;
        }
    }
#define GSP_PTR(field,offset) p->field=(void *)((char *)p->image+head.offset)
    GSP_PTR(slots,slot_offset);GSP_PTR(draws,draw_offset);GSP_PTR(updates,update_offset);
    GSP_PTR(vertices,vertex_offset);GSP_PTR(indices,index_offset);
#undef GSP_PTR
    const unsigned *map=(const void *)((char *)p->image+head.map_offset);
    for(unsigned i=0;i<head.batches;i++)if(map[i]!=~0u && (map[i]>head.sources || c->batch[i].n_vert>head.sources-map[i]))goto fail;
    for(unsigned i=0;i<head.slots;i++) {
        GrindStaticSlot *s=p->slots+i;
        if(s->model==~0u)continue;
        if(s->model>=c->h->n_chars || c->chars[s->model].nbones>CHAR_RENDER_MAX_BONES ||
           s->pass[0]>s->pass[1] || s->pass[1]>s->pass[2] || s->pass[2]>head.draws ||
           s->update>head.updates || s->count>head.updates-s->update || !grind_static_box_valid(s->center,s->extent))goto fail;
        const JgcChar *ch=c->chars+s->model;
        if(ch->nbones>64 || !ch->nbones)goto fail;
        for(unsigned b=0;b<ch->nbones;b++)if(c->bones[ch->bone0+b].parent-(int)ch->bone0>=(int)b)goto fail;
        for(unsigned j=0;j<s->count;j++) {
            GrindStaticUpdate *u=p->updates+s->update+j;
            if(u->batch>=head.batches || map[u->batch]==~0u || u->vertex>head.vertices || c->batch[u->batch].n_vert>head.vertices-u->vertex)goto fail;
            const GrindStaticSource *src=(const void *)((char *)p->image+head.source_offset+map[u->batch]*sizeof *src);
            p->work[i]+=c->batch[u->batch].n_vert;
            for(unsigned v=0;v<c->batch[u->batch].n_vert;v++) {
                int b=src[v].vertex.bone<ch->nbones ? src[v].vertex.bone:0;
                while(b>=0 && !(p->bones[i][b>>5]&(1u<<(b&31)))) {
                    p->bones[i][b>>5]|=1u<<(b&31);b=c->bones[ch->bone0+b].parent-(int)ch->bone0;
                }
            }
        }
        s->frame=0;
    }
    for(unsigned i=0;i<head.draws;i++) {
        const GrindStaticDraw *d=p->draws+i;const JgcBatch *b=&d->batch;
        if(b->vert_off>head.vertices || b->n_vert>head.vertices-b->vert_off || b->idx_off>head.indices ||
           b->n_idx>head.indices-b->idx_off || b->n_idx%3 ||
           ((b->tex&0x8000) ? (unsigned)(b->tex&0x7fff)>=p->texture_count:b->tex>=c->h->n_tex) ||
           !grind_static_box_valid(d->center,d->extent))goto fail;
        for(unsigned k=0;k<b->n_idx;k++)if(p->indices[b->idx_off+k]>=b->n_vert)goto fail;
    }
    for(unsigned i=0;i<head.vertices;i++) {
        const DrawVert *v=p->vertices+i;if(!isfinite(v->x)||!isfinite(v->y)||!isfinite(v->z)||!isfinite(v->u)||!isfinite(v->v))goto fail;
    }
    geometry=calloc(head.batches,sizeof *geometry);if(!geometry)goto fail;
    for(unsigned i=0;i<head.batches;i++) {
        geometry[i].vertices=map[i]==~0u ? NULL:(unsigned char *)p->image+head.source_offset+map[i]*sizeof(GrindStaticSource);
        geometry[i].indices=(unsigned short *)chars_batch_indices(c,c->batch+i);
    }
    /* Commit only after complete validation. Every failure retains the
       untouched ordinary renderer. Free the replaced 40-byte vertices. */
    c->geometry=geometry;free(c->vertex_data);c->vertex_data=NULL;c->verts=NULL;
    sceKernelDcacheWritebackRange(geometry,head.batches*sizeof *geometry);
    sceKernelDcacheWritebackRange(p->image,head.bytes);fclose(f);
    printf("GRIND_STATIC loaded bytes=%u source_vertices=%u world_vertices=%u draws=%u updates=%u\n",head.bytes,head.sources,head.vertices,head.draws,head.updates);return p;
fail:free(geometry);grind_static_free(p);fclose(f);return NULL;
}
/* AABB classification is six plane tests per sign; no bones, corners or
   vertices. Boxes include every source animation frame, prepared offline. */
static int grind_static_codes(const float *center,const float *extent,const float planes[6][4],unsigned mask)
{
    unsigned cross=0;if(!planes)return 0;
    for(unsigned k=0;k<6;k++)if(mask&(1u<<k)) {
        const float *p=planes[k];float d=center[0]*p[0]+center[1]*p[1]+center[2]*p[2]+p[3];
        float e=extent[0]*fabsf(p[0])+extent[1]*fabsf(p[1])+extent[2]*fabsf(p[2]);
        if(d < -e)return -1;
        if(d<=e)cross|=1u<<k;
    }
    return (int)cross;
}
void grind_static_poll(const Chars *c)
{if(prop_me_slots && prop_me_bank==c)for(unsigned i=0;i<2;i++)prop_me_poll(prop_me_slots+i);}
static GrindStaticSlot *grind_static_slot(GrindStatic *p,unsigned placement,unsigned model)
{
    if(!p || placement>=31)return NULL;
    GrindStaticSlot *s=p->slots+placement*2;if(s->model!=model)s++;
    return s->model==model ? s:NULL;
}
unsigned grind_static_work(const GrindStatic *p,unsigned placement,unsigned model,const float planes[6][4])
{
    GrindStaticSlot *s=grind_static_slot((GrindStatic *)p,placement,model);
    return s && s->count && s->count<=PROP_ME_BATCHES && grind_static_codes(s->center,s->extent,planes,63)>=0 ? p->work[s-p->slots]:0;
}
void grind_static_retire(GrindStatic *p,const Chars *c,unsigned placement)
{
    if(!p || placement>=31)return;
    for(unsigned lod=0;lod<2;lod++)chars_material_prefetch_retire(c,p->slots+placement*2+lod);
}
static int grind_static_me_match(const PropMeSlot *job,const GrindStaticSlot *s,const Chars *c,
                                const float *root,unsigned frame,const CharLight *light)
{
    return job->owner==c && job->instance==s && job->job.model==s->model &&
        job->job.frame==(float)frame && !memcmp(job->job.root,root,64) && !memcmp(&job->job.light,light,sizeof *light);
}
void grind_static_prefetch(GrindStatic *p,Chars *c,unsigned placement,unsigned model,const float *root,unsigned frame,const CharLight *light)
{
    GrindStaticSlot *s=grind_static_slot(p,placement,model);
    if(!s || !s->count || s->frame==frame || !light || s->count>PROP_ME_BATCHES ||
       p->work[s-p->slots]>PROP_ME_VERTICES)return;
    if(!prop_me_slots || prop_me_bank!=c){GRIND_STAT(grind_me_work[4]++);return;}
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
    if(!me_available()){GRIND_STAT(grind_me_work[4]++);return;}
    for(unsigned i=0;i<2;i++) {
        PropMeSlot *job=prop_me_slots+i;prop_me_poll(job);
        if(grind_static_me_match(job,s,c,root,frame,light) && (job->ticket || job->ready))return;
    }
    for(unsigned i=0;i<2;i++) {
        PropMeSlot *slot=prop_me_slots+i;if(slot->ticket)continue;
        slot->owner=c;slot->instance=s;slot->ready=0;
        PropMeJob *j=&slot->job;j->bank=*c;j->light=*light;memcpy(j->root,root,64);
        j->model=model;j->motion=0;j->frame=frame;j->count=s->count;j->vertices=0;j->phase=0;j->geometry_only=1;
        memcpy(j->bone_mask,p->bones[s-p->slots],sizeof j->bone_mask);
        for(unsigned k=0;k<s->count;k++) {
            unsigned b=p->updates[s->update+k].batch;j->batches[k]=b;j->offsets[k]=j->vertices;j->vertices+=c->batch[b].n_vert;
        }
        sceKernelDcacheWritebackInvalidateRange(j,slot->clean ? offsetof(PropMeJob,mats):sizeof *j);slot->clean=1;
        slot->ticket=me_queue_begin_visual_published(prop_me_chunk,(int)i);
        if(slot->ticket){GRIND_STAT(grind_me_work[0]++);}else {slot->owner=NULL;GRIND_STAT(grind_me_work[4]++);}
        return;
    }
    GRIND_STAT(grind_me_work[3]++);
#else
    (void)root;(void)frame;
#endif
}
static int grind_static_import(GrindStatic *p,Chars *c,GrindStaticSlot *s,const float *root,unsigned frame)
{
    if(savings_probe_hide(SAVINGS_SIGN_CPU) || !prop_me_slots || prop_me_bank!=c || !scene_light[0])return 0;
    GRIND_SCOPE(import_scope,GRIND_SIGN_IMPORT);
    for(unsigned i=0;i<2;i++) {
        PropMeSlot *job=prop_me_slots+i;prop_me_poll(job);
        if(!grind_static_me_match(job,s,c,root,frame,scene_light[0]))continue;
        if(job->ticket){GRIND_STAT(grind_me_work[2]++);return 0;}
        if(!job->ready)return 0;
        for(unsigned k=0;k<s->count;k++) {
            GrindStaticUpdate *u=p->updates+s->update+k;unsigned bytes=c->batch[u->batch].n_vert*sizeof(DrawVert);
            /* Do not replace the placement's prepared colors or UVs with
               worker source attributes. Geometry motion changes XYZ only. */
            for(unsigned v=0;v<c->batch[u->batch].n_vert;v++)
                memcpy(&p->vertices[u->vertex+v].x,&job->job.output[job->job.offsets[k]+v].x,3*sizeof(float));
            sceKernelDcacheWritebackRange(p->vertices+u->vertex,bytes);
        }
        job->ready=0;job->owner=NULL;GRIND_STAT(grind_me_work[1]++;grind_me_work[5]+=job->job.vertices);return 1;
    }
    return 0;
}
static void grind_static_pose(const GrindStatic *p,const Chars *c,const GrindStaticSlot *s,const float *root,unsigned frame,float mats[][16])
{
    const JgcChar *ch=c->chars+s->model;const unsigned *needed=p->bones[s-p->slots];
    CharSampleSpan sample;chars_sample_span_begin(c,ch,ch->motion0,frame,&sample);
    RenderMathState math;render_math_begin(&math);
    for(unsigned b=0;b<ch->nbones;b++)if(needed[b>>5]&(1u<<(b&31))) {
        CharPose pose;float local[16] __attribute__((aligned(16)));
        chars_sample_span(&sample,b,&pose);node_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
        int parent=c->bones[ch->bone0+b].parent-(int)ch->bone0;
        m_mul(mats[b],parent>=0 ? mats[parent]:root,local);
        posed_bones++;preparation_profile.built_bones++;GRIND_STAT(grind_me_work[7]++);
    }
    render_math_end(&math);
}
/* The caller owns an uninterrupted sign run. A camera-dependent fallback
   closes the run before borrowing GU state; the next prepared sign reopens
   it. Texture sampler setup is shared, with per-placement UV offsets. */
static struct {GrindStatic *owner;int active,valid,pass,blend,texture,cull,tex;unsigned front,bound,decal_priority;float u,v;} grind_static_state;
static const float (*grind_guard)[4];
void grind_static_guard(const float planes[6][4]){grind_guard=planes;}
static void grind_static_flush(void)
{
    if(!grind_static_state.valid)return;
    if(grind_static_state.decal_priority)sceGuDepthOffset(0);
    if(grind_static_state.u!=0 || grind_static_state.v!=0)sceGuTexOffset(0,0);
    sceGuDepthMask(GU_FALSE);sceGuDisable(GU_BLEND);state_end();grind_static_state.valid=0;cur_tex=-1;
}
void grind_static_scope(GrindStatic *p,int enabled)
{grind_static_flush();grind_static_state.owner=p;grind_static_state.active=p && enabled;}
int grind_static_draw(GrindStatic *p,Chars *c,unsigned placement,unsigned model,const float *root,unsigned frame,int pass,const float planes[6][4])
{
    if(!p || placement>=31 || (unsigned)pass>1)return 0;
    GrindStaticSlot *s=p->slots+placement*2;if(s->model!=model)s++;
    if(s->model!=model){grind_static_flush();return 0;}
    if(s->pass[pass]==s->pass[pass+1])return 1;
    int mask;
    {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_BOUNDS);mask=grind_static_codes(s->center,s->extent,planes,63);}
    if(mask<0)return 1;
    /* The GE clips normal screen-edge crossings. Only geometry outside its
       finite coordinate guard needs CPU clipping, as in the city renderer.
       Keep real view bounds for rejection; unsafe batches use the original
       view clipper and interpolation, including the unchanged near plane. */
    int guard_mask=mask;
    if(mask && grind_guard){guard_mask=grind_static_codes(s->center,s->extent,grind_guard,63);if(guard_mask<0)guard_mask=63;}
    if(s->count && s->frame!=frame && !grind_static_import(p,c,s,root,frame)) {
        const JgcChar *ch=c->chars+model;
        float (*mats)[16]=material_matrices;
        {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_POSE);grind_static_pose(p,c,s,root,frame,mats);}
        {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_SKIN);
        for(unsigned k=0;k<s->count;k++) {
            GrindStaticUpdate *u=p->updates+s->update+k;const JgcBatch *b=c->batch+u->batch;
            const GrindStaticSource *src=(const void *)chars_batch_vertices(c,b);
            DrawVert *v=p->vertices+u->vertex;
            cpu_skin_batches++;cpu_skin_vertices+=b->n_vert;
            for(unsigned i=0;i<b->n_vert;i++) {
                const SkinVert *in=&src[i].vertex;unsigned owner=in->bone<ch->nbones?in->bone:0;
                const float *m=mats[owner];float x=in->x,y=in->y,z=in->z;
                v[i].x=m[0]*x+m[1]*y+m[2]*z+m[3];
                v[i].y=m[4]*x+m[5]*y+m[6]*z+m[7];
                v[i].z=m[8]*x+m[9]*y+m[10]*z+m[11];
            }
            sceKernelDcacheWritebackRange(v,b->n_vert*sizeof *v);
            GRIND_STAT(p->vertices_done+=b->n_vert;grind_me_work[6]+=b->n_vert);
        }
        }
        GRIND_STAT(p->updates_done++);
    }
    s->frame=frame;
    if(grind_static_state.owner!=p || (grind_static_state.valid && grind_static_state.pass!=pass))grind_static_flush();
    if(!grind_static_state.valid) {
        float identity[16];m_ident(identity);gu_model(identity);cur_tex=-1;
        sceGuEnable(GU_DEPTH_TEST);sceGuDisable(GU_ALPHA_TEST);
        grind_static_state.owner=p;grind_static_state.valid=1;grind_static_state.pass=pass;
        grind_static_state.blend=-2;grind_static_state.texture=grind_static_state.cull=grind_static_state.tex=-1;
        grind_static_state.front=grind_static_state.bound=grind_static_state.decal_priority=0;grind_static_state.u=grind_static_state.v=0;
        sceGuDepthMask(pass?GU_TRUE:GU_FALSE);if(shadow_receiver)shadow_receiver(!pass);
    }
    for(unsigned j=s->pass[pass];j<s->pass[pass+1];j++) {
        const GrindStaticDraw *d=p->draws+j;const JgcBatch *b=&d->batch;
        int cross;
        {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_BOUNDS);cross=mask ? grind_static_codes(d->center,d->extent,planes,(unsigned)mask):0;}
        if(cross<0)continue;
        {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_MATERIAL);
        if(pass) {
            material_decal_depth(b->flags,&grind_static_state.decal_priority);
            static const int factors[8]={GU_FIX,GU_FIX,GU_OTHER_COLOR,GU_ONE_MINUS_OTHER_COLOR,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,GU_DST_ALPHA,GU_ONE_MINUS_DST_ALPHA};
            unsigned src=(b->flags&16)?(b->flags>>5)&7:4,dst=(b->flags&16)?(b->flags>>8)&7:5;
            int key=(src<<3)|dst;if(grind_static_state.blend!=key){sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,factors[src],factors[dst],src==1?0xffffff:0,dst==1?0xffffff:0);grind_static_state.blend=key;}
        }else if(grind_static_state.blend!=-1){fade_blend();grind_static_state.blend=-1;}
        int textured=!(b->flags&4);if(grind_static_state.texture!=textured){if(textured)sceGuEnable(GU_TEXTURE_2D);else sceGuDisable(GU_TEXTURE_2D);grind_static_state.texture=textured;}
        if(textured) {
            float u=(int)b->tex==material_uv_texture?material_uv_u:0,v=(int)b->tex==material_uv_texture?material_uv_v:0;
            int rebound=grind_static_state.tex!=b->tex;
            if(rebound) {
                if(b->tex&0x8000) {
                    const JgcTex *t=p->textures+(b->tex&0x7fff);
                    char_texture_layout(t,!grind_static_state.bound);
                    if(!grind_static_state.bound)sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
                    char_set_wrap(0); /* atlas regions already contain the original filter footprint */
                    sceGuClutLoad(32,(char *)p->image+t->off_clut);
                    sceGuTexImage(0,t->w,t->h,t->w,(char *)p->image+t->off_pix);
                }else{
                    unsigned wrap=scrolling_wrap(c,b->tex,u,v);
                    if(!grind_static_state.bound)bind_tex_sampler(c,b->tex,wrap);
                    else bind_tex_image_sampler(c,b->tex,wrap);
                }
                grind_static_state.bound=1;
                grind_static_state.tex=b->tex;cur_tex=b->tex;
            }
            if(u!=grind_static_state.u || v!=grind_static_state.v){
                if(!rebound && !(b->tex&0x8000))char_set_wrap(scrolling_wrap(c,b->tex,u,v));
                sceGuTexOffset(u,v);grind_static_state.u=u;grind_static_state.v=v;
            }
        }
        int culled=!(b->flags&2);if(grind_static_state.cull!=culled){if(culled)sceGuEnable(GU_CULL_FACE);else sceGuDisable(GU_CULL_FACE);grind_static_state.cull=culled;}
        if(culled && !grind_static_state.front){sceGuFrontFace(GU_CCW);grind_static_state.front=1;}
        }
        int unsafe=cross;
        if(cross && grind_guard)unsafe=guard_mask ? grind_static_codes(d->center,d->extent,grind_guard,(unsigned)guard_mask):0;
        cel_values=NULL;material_planes=unsafe?planes:NULL;material_clip_mask=(unsigned)cross;
        DrawVert *v=p->vertices+b->vert_off;const unsigned short *idx=p->indices+b->idx_off;
        if(pass && material_sort_forward)idx=material_depth_indices(v,idx,b->n_idx);
        {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_CLIP);draw_skin(c,b,v,idx);}
    }
    material_planes=NULL;material_clip_mask=63;
    if(!grind_static_state.active)grind_static_flush();
    return 1;
}
