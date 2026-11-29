/* CPU-owned matrices and classifications survive unrelated actors/passes.
   A hit skips sampling every bone just to discover its pose is unchanged.
   Camera planes are compared by value, never by the caller's stack address. */
struct CharMaterialInstance {
    const Chars *bank;
    const CharMaterialBounds *bounds;
    unsigned capacity,ci,revision,valid,world_valid,guard_valid,visible;
    int motion,explicit_pose;
    float frame,root[16],world[6][4],guard[6][4];
    unsigned hierarchy_generation;
#if GRIND_RENDER_PROFILING
    unsigned hierarchy_hits,visibility_hits,guard_hits;
#endif
    float matrices[][16] __attribute__((aligned(16)));
};
static CharMaterialInstance *material_instance;
static unsigned material_instance_revision;
CharMaterialInstance *chars_material_instance_create(unsigned bones)
{
    if(!bones || bones>CHAR_RENDER_MAX_BONES)return NULL;
    size_t bytes=sizeof(CharMaterialInstance)+bones*(16*sizeof(float)+2);
    CharMaterialInstance *p=memalign(16,bytes);
    if(p){memset(p,0,bytes);p->capacity=bones;}
    return p;
}
void chars_material_instance_free(CharMaterialInstance *p)
{if(material_instance==p)material_instance=NULL;free(p);}
void chars_material_instance_scope(CharMaterialInstance *p,unsigned revision)
{material_instance=p;material_instance_revision=revision;}
void chars_material_instance_work(const CharMaterialInstance *p,unsigned out[4])
{
    memset(out,0,4*sizeof *out);if(!p)return;
    out[0]=p->hierarchy_generation;
#if GRIND_RENDER_PROFILING
    out[1]=p->hierarchy_hits;
    out[2]=p->visibility_hits;out[3]=p->guard_hits;
#endif
}
static CharMaterialInstance *material_instance_prepare(const Chars *c,unsigned ci,
    const float root[16],const CharPose *poses,int motion,float frame)
{
    CharMaterialInstance *p=material_instance;const JgcChar *ch=c->chars+ci;
    if(!p || ch->nbones>p->capacity || c->motion_owner)return NULL;
    if(p->valid && p->bank==c && p->ci==ci && p->revision==material_instance_revision &&
       p->motion==motion && p->frame==frame && p->explicit_pose==!!poses && !memcmp(p->root,root,64)) {
#if GRIND_RENDER_PROFILING
        p->hierarchy_hits++;
#endif
        return p;
    }
    prepare_hierarchy(c,ci,root,poses,motion,frame,-1,0,0,-1,0,0,p->matrices,0);
    p->bank=c;p->ci=ci;p->revision=material_instance_revision;p->motion=motion;
    p->frame=frame;p->explicit_pose=!!poses;memcpy(p->root,root,64);
    p->valid=1;p->world_valid=p->guard_valid=0;p->hierarchy_generation++;return p;
}
static int material_instance_visible(CharMaterialInstance *p,const Chars *c,const JgcChar *ch,float mats[][16])
{
    if(!p || !world_planes)return posed_actor_visible(c,ch,mats,0);
    if(p->world_valid && !memcmp(p->world,world_planes,sizeof p->world)){
#if GRIND_RENDER_PROFILING
        p->visibility_hits++;
#endif
        return p->visible;
    }
    p->visible=posed_actor_visible(c,ch,mats,0);memcpy(p->world,world_planes,sizeof p->world);p->world_valid=1;
    return p->visible;
}
static void material_instance_codes(CharMaterialInstance *p,const Chars *c,const JgcChar *ch,
    float mats[][16],const float planes[6][4],unsigned char *cross,unsigned char *outside)
{
    const CharMaterialBounds *boxes=material_bounds_bank==c?material_bounds:NULL;
    unsigned char *saved=p?(unsigned char *)(p->matrices+p->capacity):NULL;
    if(p && p->guard_valid && p->bounds==boxes && !memcmp(p->guard,planes,sizeof p->guard)) {
        memcpy(cross,saved,ch->nbones);memcpy(outside,saved+p->capacity,ch->nbones);
#if GRIND_RENDER_PROFILING
        p->guard_hits++;
#endif
        return;
    }
    material_guard_codes(c,ch,mats,planes,cross,outside);
    if(p){memcpy(saved,cross,ch->nbones);memcpy(saved+p->capacity,outside,ch->nbones);
        memcpy(p->guard,planes,sizeof p->guard);p->bounds=boxes;p->guard_valid=1;}
}
