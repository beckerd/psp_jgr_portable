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
/* Fixed placement, exact default-light renderer. The existing pinned cache
   owns the vertices; pose revision and bank/batch/instance identify them.
   Keep the original float lighting constants, including unlit materials. */
void grind_lift_draw_cached(Chars *c,unsigned model,const float *root,const CharPose *pose,unsigned revision,
                            CharMaterialInstance *instance,int pass,const float planes[6][4])
{
    const void *saved_instance=material_cache_instance;unsigned saved_revision=material_cache_revision;
    int saved_default=material_cache_default_light;
    if(instance && !scene_light[0] && !scene_light[1]) {
        if(instance->valid && memcmp(instance->root,root,64))forget_material_cache(c);
        material_cache_default_light=1;chars_material_cache_scope(instance,(revision<<1)|!!source_lighting_enabled);
    }
    chars_draw_material_pose_clipped(c,model,root,pose,pass,planes);
    material_cache_default_light=saved_default;chars_material_cache_scope(saved_instance,saved_revision);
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
    JgcTex *textures;unsigned texture_count;
    unsigned bones[62][2],work[62];};
unsigned grind_static_hash(unsigned h,const void *data,unsigned size)
{const unsigned char *p=data;for(unsigned i=0;i<size;i++)h=(h^p[i])*16777619u;return h;}
unsigned grind_static_source_hash(const Chars *c,unsigned h)
{
    const unsigned at[5]={0,c->h->off_verts,c->h->off_idx,c->h->off_motions,c->h->off_pix};
    for(unsigned i=0;i<4;i++)h=grind_static_hash(h,chars_data(c,at[i]),at[i+1]-at[i]);
    return h;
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
            if(t->w<16 || t->w>256 || t->h<8 || t->h>256 || (t->w&(t->w-1)) || (t->h&(t->h-1)) ||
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
static struct {GrindStatic *owner;int active,valid,pass,blend,texture,cull,tex;unsigned front,bound;float u,v;} grind_static_state;
static const float (*grind_guard)[4];
void grind_static_guard(const float planes[6][4]){grind_guard=planes;}
static void grind_static_flush(void)
{
    if(!grind_static_state.valid)return;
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
        grind_static_state.front=grind_static_state.bound=0;grind_static_state.u=grind_static_state.v=0;
        sceGuDepthMask(pass?GU_TRUE:GU_FALSE);if(shadow_receiver)shadow_receiver(!pass);
    }
    for(unsigned j=s->pass[pass];j<s->pass[pass+1];j++) {
        const GrindStaticDraw *d=p->draws+j;const JgcBatch *b=&d->batch;
        int cross;
        {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_BOUNDS);cross=mask ? grind_static_codes(d->center,d->extent,planes,(unsigned)mask):0;}
        if(cross<0)continue;
        {FPS_RENDER_DETAIL(detail,FPS_RENDER_HOUSE_MATERIAL);
        if(pass) {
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
                    if(!grind_static_state.bound){sceGuClutMode(GU_PSM_8888,0,0xff,0);sceGuTexMode(GU_PSM_T8,0,0,1);
                        sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexFilter(GU_LINEAR,GU_LINEAR);}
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
