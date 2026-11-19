/* The six intact Kogane windows share their indices/materials. Their X
   translations are accumulated at each bone before skinning, so retain the
   actual world-space positions used by the CPU clipper for each placement. */
typedef struct {float low[3],high[3];unsigned start;} BindGeometryBatch;
struct CharBindGeometry {
    const Chars *bank;unsigned model,first;
    float root[16];CharLight light;DrawVert *vertices;
    BindGeometryBatch batch[];
};
static const CharBindGeometry *bind_geometry;
void chars_bind_geometry_scope(const CharBindGeometry *p){bind_geometry=p;}
static int bind_geometry_lighting_supported(void)
{
    return !recovery_active && !event_actor_material && !hud_normal_light &&
        hud_reciprocal_scale==1.f && hud_depth_shift==0.f;
}
int chars_bind_geometry_matches(const CharBindGeometry *p,const CharLight *light)
{
    return p && light && bind_geometry_lighting_supported() && !memcmp(&p->light,light,sizeof *light);
}
CharBindGeometry *chars_bind_geometry_create(Chars *c,unsigned ci,const float root[16],const CharLight *light)
{
    if(!c || !c->h || ci>=c->h->n_chars || c->vert_stride!=40 || c->lighting || !light || !root ||
       !bind_geometry_lighting_supported())return NULL;
    const JgcChar *ch=c->chars+ci;
    if(!ch->nbones || ch->nbones>28)return NULL;
    unsigned first=0,count=0,total=0;
    for(unsigned i=0;i<ch->nbones;i++) {
        const JgcBone *bone=c->bones+ch->bone0+i;
        if(!bone->nbatch)continue;
        if(!count)first=bone->batch0;
        if(bone->batch0!=first+count || bone->batch0>c->h->n_batches ||
           bone->nbatch>c->h->n_batches-bone->batch0 || bone->nbatch>64u-count)return NULL;
        for(unsigned j=0;j<bone->nbatch;j++) {
            const JgcBatch *b=c->batch+bone->batch0+j;
            if(((b->flags>>12)&3)!=1 || (b->flags&(8|2048)) || !b->n_vert ||
               b->n_vert>CHAR_CPU_SKIN_VERTICES || b->n_vert>1024u-total)return NULL;
            total+=b->n_vert;
        }
        count+=bone->nbatch;
    }
    if(!count)return NULL;
    size_t head=(sizeof(CharBindGeometry)+count*sizeof(BindGeometryBatch)+63u)&~(size_t)63u;
    CharBindGeometry *p=memalign(64,head+total*sizeof(DrawVert));if(!p)return NULL;
    p->bank=c;p->model=ci;p->first=first;p->light=*light;memcpy(p->root,root,64);
    p->vertices=(DrawVert *)((unsigned char *)p+head);
    const CharLight *old_light=scene_light[0];const void *old_instance=material_cache_instance;
    scene_light[0]=light;material_cache_instance=NULL;
    memset(cel_local_valid,0,sizeof cel_local_valid);
    prepare_hierarchy(c,ci,root,NULL,-1,0,-1,0,0,-1,0,0,material_matrices,0);
    unsigned at=0;
    for(unsigned i=0;i<count;i++) {
        const JgcBatch *b=c->batch+first+i;BindGeometryBatch *batch=p->batch+i;
        DrawVert *v=skin_batch(c,ch,b,material_matrices);
        memcpy(p->vertices+at,v,b->n_vert*sizeof *v);batch->start=at;at+=b->n_vert;
        for(unsigned k=0;k<3;k++){batch->low[k]=INFINITY;batch->high[k]=-INFINITY;}
        for(unsigned j=0;j<b->n_vert;j++) {
            float xyz[]={v[j].x,v[j].y,v[j].z};
            for(unsigned k=0;k<3;k++) {
                if(!isfinite(xyz[k])){batch->low[k]=batch->high[k]=NAN;continue;}
                if(xyz[k]<batch->low[k])batch->low[k]=xyz[k];
                if(xyz[k]>batch->high[k])batch->high[k]=xyz[k];
            }
        }
    }
    scene_light[0]=old_light;material_cache_instance=old_instance;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(p->vertices,total*sizeof *p->vertices);
#endif
    return p;
}
