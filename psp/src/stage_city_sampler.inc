/* The original city frequently uses clamped edges just outside one tile.
   Recover the two sampler axes independently from each batch's UV extent.
   The tighter margins keep intentional repeating strips in shared atlases.
   They were checked against every source triangle and every available mip.
   Binding includes the sampler so two batches may still share one image. */
#define STAGE_SAMPLER_BATCHES 5632u
#define STAGE_SAMPLER_STRIDE 512u
static const Stage *stage_sampler_owner;
static unsigned char stage_sampler_modes[STAGE_SAMPLER_BATCHES/4];
typedef struct {unsigned char stage,texture;float u,v;} StageSamplerLimit;
static const StageSamplerLimit stage_sampler_limits[]={
    {1,0,130,130},{1,2,130,130},{1,3,1,4},{1,4,.125f,1},{1,5,1,130},
    {1,12,130,130},{1,147,130,130},{1,152,130,130},{1,32,.031373f,.125f},{1,217,.0039216f,.125f},
    {2,53,.031373f,.125f},{2,60,-2.f,-2.f},{2,117,130,4},
    {2,118,.125f,-1.f/256},{2,119,130,-1.f/256},{2,120,.125f,-1.f/256},
    {2,121,-1.f/256,.125f},{2,169,.125f,-1.f/256},
    {3,97,.125f,0.f},{5,127,.125f,-1.f/256},
    {6,14,.125f,.031373f},{6,116,.0156863f,.125f},{6,131,130,130}
};
static unsigned stage_sampler_mode(const Stage *s,const JgsBatch *b)
{
    if(stage_sampler_owner!=s)return 0;
    unsigned index=(unsigned)(b-s->batch);
    if(s->grind_address && s->grind_address->mode[index]!=GRIND_KEEP_SAMPLER){
        unsigned mode=s->grind_address->mode[index];
        return mode&GRIND_CITY_CLAMP_RUN ? 0:mode;
    }
    return (stage_sampler_modes[index/4]>>(2*(index%4)))&3;
}
static int stage_sampler_key(const Stage *s,const JgsBatch *b)
{
    if(stage_shibuya_window_batch(s,b))return SHIBUYA_WINDOW_BINDING;
    return b->flags&JGS_B_NOTEX ? -2:(int)(b->tex+stage_sampler_mode(s,b)*STAGE_SAMPLER_STRIDE);
}
static unsigned stage_sampler_texture(const Stage *s,unsigned key)
{
    if(key==SHIBUYA_WINDOW_BINDING && shibuya_window.owner==s)return SHIBUYA_WINDOW;
    return stage_sampler_owner==s ? key%STAGE_SAMPLER_STRIDE:key;
}
static int stage_sampler_only(const Stage *s,int current,int next)
{
    return stage_sampler_owner==s && current>=0 && next>=0 &&
           ((current^next)&(STAGE_SAMPLER_STRIDE-1u))==0;
}
static void stage_sampler_apply(unsigned key)
{
    unsigned mode=key/STAGE_SAMPLER_STRIDE;
    sceGuTexWrap(mode&2 ? GU_CLAMP:GU_REPEAT,mode&1 ? GU_CLAMP:GU_REPEAT);
}
static unsigned stage_sampler_word(unsigned mode)
{
    unsigned u=mode&2 ? GU_CLAMP:GU_REPEAT,v=mode&1 ? GU_CLAMP:GU_REPEAT;
    return 0xc7000000u|u|(v<<8); /* GE TEXWRAP */
}
static void stage_sampler_prepare(Stage *s,unsigned stage,unsigned key)
{
    /* JRS has verified the metadata. Prepared Grind banks retain the source
       material indices and append any alternate texture bindings. */
    static const unsigned keys[]={0,0xcc6c6791u,0xd7ce59d8u,0xe9eefc31u,0,0x6f21f855u,0xb5fff677u};
    stage_sampler_owner=NULL;
    if(stage>=sizeof keys/sizeof *keys || !keys[stage] ||
       (keys[stage]!=key && !(stage==6 && (key==0xe2db52f8u || key==0x68f02265u || key==0x1c52d959u || key==0xb2f38b65u || key==0xbcc41b89u))) ||
       s->h->n_batch>STAGE_SAMPLER_BATCHES || s->h->n_tex>STAGE_SAMPLER_STRIDE)return;
    float limits[STAGE_SAMPLER_STRIDE][2];
    for(unsigned i=0;i<s->h->n_tex;i++)limits[i][0]=limits[i][1]=.125f;
    for(unsigned i=0;i<sizeof stage_sampler_limits/sizeof *stage_sampler_limits;i++) {
        const StageSamplerLimit *l=stage_sampler_limits+i;
        if(l->stage==stage && l->texture<s->h->n_tex){limits[l->texture][0]=l->u;limits[l->texture][1]=l->v;}
    }
    memset(stage_sampler_modes,0,(s->h->n_batch+3)/4);
    for(unsigned i=0;i<s->h->n_batch;i++) {
        const JgsBatch *b=s->batch+i;
        if(!b->n_idx || b->flags&JGS_B_NOTEX || b->tex>=s->h->n_tex)continue;
        const JgsVert *verts=stage_batch_vertices(s,b);
        float u=limits[b->tex][0],v=limits[b->tex][1];
        unsigned mode=3;
        for(unsigned j=0;j<b->n_vert && mode;j++) {
            if(verts[j].u < -u || verts[j].u-1.f > u)mode&=~2u;
            if(verts[j].v < -v || verts[j].v-1.f > v)mode&=~1u;
        }
        if(stage==1 && shibuya_window.owner==s && b->tex==SHIBUYA_WINDOW){
            /* BLD 160 clamps V. BLD 134 repeats both axes. */
            mode=(i==1144 || i==3688) ? 1:0;
        }
        if(stage==6 && key==0xbcc41b89u){
            /* The mirrored image already contains both halves of the U
               period. The mixed atlas has gutters in U and tiles in V. */
            if(b->tex==130)mode=1;
            if(b->tex==131)mode=2;
            /* These three instances of the same far reflection strip clamp
               both axes in the Dreamcast material, including beyond U=1. */
            if(b->tex==22 && (i==1135 || i==1157 || i==1179))mode=3;
        }
        stage_sampler_modes[i/4]|=(unsigned char)(mode<<(2*(i%4)));
    }
    /* These isolated strips share the UV range of adjacent clamped
       architecture. Preserve their original repeat axes. The long
       wall strips below use a stretched clamped edge past one tile. */
    static const struct {unsigned short batch;unsigned char stage,clear,set;} strips[]={
        {2528,1,2,0},
        {1811,2,2,0},{1837,2,1,0},{1878,2,1,0},{2196,2,3,0},
        {2223,2,1,0},{2228,2,1,0},{2518,2,1,0},{2522,2,1,0},{2546,2,1,0},
        {2177,2,0,1},{2209,2,0,1},{2211,2,0,1},{2217,2,0,2}
    };
    for(unsigned j=0;j<sizeof strips/sizeof *strips;j++)if(strips[j].stage==stage) {
        unsigned i=strips[j].batch,shift=2*(i%4);
        stage_sampler_modes[i/4]&=(unsigned char)~(strips[j].clear<<shift);
        stage_sampler_modes[i/4]|=(unsigned char)(strips[j].set<<shift);
    }
    stage_sampler_owner=s;
}
