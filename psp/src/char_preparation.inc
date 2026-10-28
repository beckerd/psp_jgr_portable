/* Value-checked hierarchy reuse across passes AND frames. Storage replaces GU arena
   space; it never owns animation/asset data or clipped vertices. */
#define PREP_BONES 256u
#define PREP_SLOTS 16u
typedef struct {
    const Chars *bank;
    unsigned ci,first,count,valid;
    float root[16];
} PreparedHierarchy;
static PreparedHierarchy prepared_hierarchies[PREP_SLOTS];
static float prepared_matrices[PREP_BONES][16] __attribute__((aligned(16)));
static CharPose prepared_poses[PREP_BONES];
static short prepared_parents[PREP_BONES];
static unsigned preparation_cursor,preparation_victim;
/* Fixed local pose, live nozzle/root. Compose parents in the original order. */
static struct {
    const Chars *bank;unsigned ci,count;int motion;float frame;
    float local[3][16] __attribute__((aligned(16)));
} fixed_effect;
static int fixed_effect_scope;
/* Pickups share one-bone animation phases, but each keeps its live root.
   CPU-only storage: never referenced by a submitted GE packet. */
#define PICKUP_LOCAL_SLOTS 8u
static struct {
    float matrix[16] __attribute__((aligned(16)));
    const Chars *bank;
    unsigned ci;int motion;float frame;
} pickup_locals[PICKUP_LOCAL_SLOTS];
static unsigned pickup_local_victim;
typedef char preparation_budget[(sizeof prepared_hierarchies+sizeof prepared_matrices+
    sizeof prepared_poses+sizeof prepared_parents+sizeof fixed_effect+sizeof pickup_locals+
    128<=CHAR_PREPARATION_BYTES) ? 1:-1];
#ifdef JGR_PREPARATION_REFERENCE
static int preparation_enabled;
#else
static int preparation_enabled=1;
#endif
void chars_preparation_mode(int enabled){preparation_enabled=!!enabled;}
static void preparation_begin(void)
{/* Every root, local pose and parent is checked by prepare_hierarchy.
    Bank release invalidates ownership. A new frame alone changes none of
    those values, so keep immutable prop transforms in the bounded pool. */}
static void forget_preparation(const Chars *c)
{
    for(unsigned i=0;i<PREP_SLOTS;i++)if(prepared_hierarchies[i].bank==c)prepared_hierarchies[i].bank=NULL;
    if(fixed_effect.bank==c)fixed_effect.bank=NULL;
    for(unsigned i=0;i<PICKUP_LOCAL_SLOTS;i++)if(pickup_locals[i].bank==c)pickup_locals[i].bank=NULL;
}
static const float *pickup_local_matrix(const Chars *c,unsigned ci,int mi,float frame)
{
    const JgcChar *ch=c->chars+ci;
    if(ch->nbones!=1 || c->bones[ch->bone0].parent>=0 || c->motion_owner || !isfinite(frame))return NULL;
    unsigned slot=PICKUP_LOCAL_SLOTS;
    for(unsigned i=0;i<PICKUP_LOCAL_SLOTS;i++) {
        if(pickup_locals[i].bank==c && pickup_locals[i].ci==ci &&
           pickup_locals[i].motion==mi && pickup_locals[i].frame==frame)return pickup_locals[i].matrix;
        if(!pickup_locals[i].bank)slot=i;
    }
    if(slot==PICKUP_LOCAL_SLOTS)slot=pickup_local_victim++%PICKUP_LOCAL_SLOTS;
    /* This one-bone cache owns its sampling: no search/join of ME actor jobs. */
    CharSampleCursor sample;CharPose pose;
    chars_sample_prepare(c,ch,mi,frame,&sample);chars_sample_prepared(&sample,0,&pose);
    /* draw_posed already owns the render math registers. */
    node_matrix(pickup_locals[slot].matrix,pose.ev,pose.pos,pose.ang,pose.scl);
    pickup_locals[slot].bank=c;pickup_locals[slot].ci=ci;
    pickup_locals[slot].motion=mi;pickup_locals[slot].frame=frame;
    return pickup_locals[slot].matrix;
}
static PreparedHierarchy *preparation_slot(const Chars *c,unsigned ci,const float *root)
{
    const JgcChar *ch=c->chars+ci;
    if(!preparation_enabled || !ge_packets_active || !ch->nbones || ch->nbones>PREP_BONES)return NULL;
    PreparedHierarchy *empty=NULL;
    for(unsigned i=0;i<PREP_SLOTS;i++) {
        PreparedHierarchy *p=prepared_hierarchies+i;
        if(p->bank==c && p->ci==ci && p->count==ch->nbones && !memcmp(p->root,root,64))return p;
        if(!p->bank)empty=p;
    }
    unsigned first=preparation_cursor;
    if(first+ch->nbones>PREP_BONES)first=0;
    for(unsigned i=0;i<PREP_SLOTS;i++) {
        PreparedHierarchy *p=prepared_hierarchies+i;
        if(p->bank && first<p->first+p->count && p->first<first+ch->nbones){p->bank=NULL;empty=p;}
    }
    PreparedHierarchy *p=empty ? empty:prepared_hierarchies+(preparation_victim++%PREP_SLOTS);
    *p=(PreparedHierarchy){.bank=c,.ci=ci,.first=first,.count=ch->nbones};
    memcpy(p->root,root,64);preparation_cursor=first+ch->nbones;return p;
}
static float (*prepare_hierarchy(const Chars *c,unsigned ci,const float *root,
    const CharPose *poses,int mi,float frame,int mi2,float frame2,float weight,
    int overlay,float overlay_frame,float overlay_weight,float fallback[][16],int allow_cache))[16]
{
    const JgcChar *ch=c->chars+ci;
    PreparedHierarchy *entry=allow_cache ? preparation_slot(c,ci,root):NULL;
    if(fixed_effect_scope && !poses && mi2<0 && overlay<0 && ch->nbones<=3 && isfinite(frame)) {
        RenderMathState math;render_math_begin(&math);
        if(fixed_effect.bank!=c || fixed_effect.ci!=ci || fixed_effect.count!=ch->nbones ||
           fixed_effect.motion!=mi || fixed_effect.frame!=frame) {
            CharSampleSpan primary;chars_sample_span_begin(c,ch,mi,frame,&primary);
            for(unsigned b=0;b<ch->nbones;b++) {
                CharPose pose;chars_sample_span(&primary,b,&pose);
                node_matrix(fixed_effect.local[b],pose.ev,pose.pos,pose.ang,pose.scl);
            }
            fixed_effect.bank=c;fixed_effect.ci=ci;fixed_effect.count=ch->nbones;
            fixed_effect.motion=mi;fixed_effect.frame=frame;
        }
        for(unsigned b=0;b<ch->nbones;b++) {
            int parent=c->bones[ch->bone0+b].parent-(int)ch->bone0;
            m_mul(fallback[b],parent>=0 ? fallback[parent]:root,fixed_effect.local[b]);
        }
        posed_bones+=ch->nbones;preparation_profile.built_bones+=ch->nbones;
        render_math_end(&math);return fallback;
    }
    CharSampleSpan primary,secondary,over;
    if(!poses)chars_sample_span_begin(c,ch,mi,frame,&primary);
    if(mi2>=0)chars_sample_span_begin(c,ch,mi2,frame2,&secondary);
    if(overlay>=0)chars_sample_span_begin(c,ch,overlay,overlay_frame,&over);
    float (*mats)[16]=entry ? prepared_matrices+entry->first:fallback;
    unsigned char changed[CHAR_RENDER_MAX_BONES];
    RenderMathState math;render_math_begin(&math);
    if(!entry) {
        for(unsigned bi=0;bi<ch->nbones;bi++) {
            CharPose pose;float local[16] __attribute__((aligned(16)));
            if(poses)pose=poses[bi];else chars_sample_span(&primary,bi,&pose);
            if(mi2>=0){CharPose other;chars_sample_span(&secondary,bi,&other);chars_blend_pose(&pose,&other,weight);}
            if(overlay>=0)chars_overlay_span(&over,bi,overlay_weight,&pose);
            node_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
            int parent=c->bones[ch->bone0+bi].parent-(int)ch->bone0;
            m_mul(mats[bi],parent>=0 ? mats[parent]:root,local);
        }
        posed_bones+=ch->nbones;preparation_profile.built_bones+=ch->nbones;
        render_math_end(&math);return mats;
    }
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        const JgcBone *b=c->bones+ch->bone0+bi;CharPose pose;
        if(poses)pose=poses[bi];else chars_sample_span(&primary,bi,&pose);
        if(mi2>=0){CharPose other;chars_sample_span(&secondary,bi,&other);chars_blend_pose(&pose,&other,weight);}
        if(overlay>=0)chars_overlay_span(&over,bi,overlay_weight,&pose);
        int parent=b->parent-(int)ch->bone0;
        unsigned at=entry ? entry->first+bi:0;
        int reuse=entry && entry->valid && prepared_parents[at]==parent &&
            !memcmp(prepared_poses+at,&pose,sizeof pose) && (parent<0 || !changed[parent]);
        changed[bi]=!reuse;
        if(reuse){preparation_profile.reused_bones++;continue;}
        float local[16] __attribute__((aligned(16)));
        node_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
        m_mul(mats[bi],parent>=0 ? mats[parent]:root,local);
        if(entry){prepared_poses[at]=pose;prepared_parents[at]=(short)parent;}
        posed_bones++;preparation_profile.built_bones++;
    }
    render_math_end(&math);if(entry)entry->valid=1;
    return mats;
}
