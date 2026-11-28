/* JGC1-3 do not retain the Ninja clamp flags. Recover non-tiling axes
   from the geometry that actually uses each texture. The 1/32 margin
   includes the small UV overshoots in the authored clamped artwork.
   Every material sharing an image must agree before its axis can clamp. */
enum { CHAR_CLAMP_U=1,CHAR_CLAMP_V=2,CHAR_SAMPLER_SEEN=4,CHAR_SAMPLER_GENERATED=8 };

static unsigned char *char_sampler_memory(const Chars *c)
{
    /* Fragmented banks already own a copied texture directory. Their wrap
       bytes follow it. Contiguous and sectioned banks own just the bytes. */
    if(c->texture_metadata && c->texture_metadata==(const unsigned char *)c->tex)
        return c->texture_metadata+c->h->n_tex*sizeof *c->tex;
    return c->texture_metadata;
}

static unsigned char_model_wrap(const Chars *c,unsigned texture)
{
    const unsigned char *samplers=char_sampler_memory(c);
    return samplers ? samplers[texture]&(CHAR_CLAMP_U|CHAR_CLAMP_V):0;
}

/* A T8 RGBA palette loads in blocks of eight entries. The top six sampler
   bits hold the number of blocks to omit; absent metadata uses all 32. */
static unsigned char_clut_blocks(const Chars *c,unsigned texture)
{
    const unsigned char *samplers=char_sampler_memory(c);
    return samplers ? 32u-(samplers[texture]>>2):32u;
}

static unsigned image_clut_blocks(const unsigned char *pixels,unsigned bytes)
{
    unsigned highest=0;
    for(unsigned i=0;i<bytes;i++){
        if(pixels[i]>=248)return 32;
        if(pixels[i]>highest)highest=pixels[i];
    }
    return 1+(highest>>3);
}

static unsigned char_wrap_ge(unsigned wrap)
{return (wrap&CHAR_CLAMP_U)|((wrap&CHAR_CLAMP_V)<<7);}

static void char_set_wrap(unsigned wrap)
{sceGuTexWrap(wrap&CHAR_CLAMP_U ? GU_CLAMP:GU_REPEAT,wrap&CHAR_CLAMP_V ? GU_CLAMP:GU_REPEAT);}

/* These images have authored clamp overshoots or repeat on axes whose UV
   bounds look clamped. Compare dimensions and a palette prefix first, then
   verify every palette and pixel word if the rule could change a sampler.
   The rules are sorted by prefix; each axis was checked against the original
   strips in all 336 banks. Generated environment coordinates bypass them. */
static const struct CharSamplerRule {
    unsigned prefix,identity;
    unsigned short width,height;
    unsigned char clamp,repeat;
} char_sampler_rules[]={
    {0x0254f801u,0x514dd98du,128,128,3,0}, /* movie20 */
    {0x0254f801u,0x87331f8cu,128,128,3,0}, /* movie21 */
    {0x0826b222u,0x2a04623du, 64, 64,3,0}, /* garage */
    {0x0f621df6u,0xda3360ceu,128,128,3,0}, /* scene3025 */
    {0x10688c2au,0xb9fda76au,128,128,0,2}, /* movie01 */
    {0x139761c8u,0x0ab4b753u,128,128,3,0}, /* spraychar02 */
    {0x23171f9eu,0x9f376d1eu,128,128,3,0}, /* movie07 */
    {0x23c37fa1u,0xa8ddc818u,128,128,3,0}, /* movie22 */
    {0x27ad0d33u,0x9b8b33d1u,256,256,3,0}, /* garage */
    {0x284a5b6du,0xeb0418b6u,128,128,3,0}, /* movie05 */
    {0x2ee742f7u,0xe85cb57cu, 64, 64,3,0}, /* movie27 */
    {0x3544a32du,0x08d294feu,128,128,3,0}, /* movie20 */
    {0x3c9e418du,0xc16401b1u,512,512,0,1}, /* grind_signs */
    {0x415a95d5u,0x4a9e1ce2u,256,256,3,0}, /* chars */
    {0x5a15cc76u,0xdbe99d06u, 16,  8,3,0}, /* movie16 */
    {0x5a9b6c50u,0xa8fe9215u,128,128,3,0}, /* spraychar06 */
    {0x621af9a5u,0x71ebb0cau,128,128,3,0}, /* heliwreck */
    {0x6a3dc657u,0xa8c24a2eu,128,128,3,0}, /* movie20 */
    {0x7395b492u,0xddc3ecc2u, 32, 32,3,0}, /* movie20 */
    {0x751532d0u,0x1225d67eu, 64, 64,3,0}, /* movie27 */
    {0x77c18790u,0xe99986f2u, 32, 32,1,0}, /* movie14 */
    {0x84814a91u,0x116b1d45u,128, 64,3,0}, /* movie24 */
    {0x87f60ea5u,0xe8da0c09u,128,128,3,0}, /* movie20 */
    {0x8889a2c5u,0x58550774u,128,128,2,0}, /* movie01 */
    {0x9b5cf295u,0x185709e5u, 64, 64,0,2}, /* movie27 */
    {0x9f335a5du,0xef9c5f16u, 64, 64,3,0}, /* scenefx */
    {0xa04b0272u,0xd023e573u,128,128,2,0}, /* movie20 */
    {0xa15df7beu,0x09ccd295u,128,128,3,0}, /* movie12 */
    {0xaa1298b7u,0x791c54dfu,128,128,3,0}, /* movie20 */
    {0xac7e0f93u,0x2fd83471u,256,256,3,0}, /* chars */
    {0xc2010402u,0xdb53c503u,128,128,3,0}, /* movie01 */
    {0xca07d51fu,0x0ccc462eu,128,128,3,0}, /* movie20 */
    {0xd658cf01u,0x3a868a23u,128,128,0,2}, /* staffsky */
    {0xddb487ddu,0xdfb487b4u, 64, 64,3,0}, /* movie27 */
    {0xdf673df5u,0x6f1824fau,128,128,0,2}, /* movie14 */
    {0xdfa8f60eu,0xde685788u,128,128,3,0}, /* movie16 */
    {0xeb19ededu,0xc5b8c83fu,128,128,3,0}, /* movie16 */
    {0xefa5b865u,0x60b13081u,128,128,2,0}, /* movie12 */
    {0xf280442eu,0x56df6d07u,128,128,3,0}, /* movie27 */
    {0xf4052459u,0x7078b1edu,128,128,3,0}, /* movie27 */
    {0xf9b617fcu,0x4b9b42f9u,128,128,3,0}, /* movie04 */
    {0xff0b7fe7u,0xdf3136f8u,512,512,0,1}, /* grind_signs */
    {0xfff1e6c5u,0x98f032b7u, 64, 64,3,0}, /* movie20 */
};

static unsigned char_sampler_hash(unsigned hash,const unsigned char *data,unsigned bytes)
{
    for(unsigned i=0;i<bytes;i+=4){
        unsigned word;memcpy(&word,data+i,4);hash=(hash^word)*16777619u;
    }
    return hash;
}

static unsigned char_authored_wrap(const Chars *c,unsigned tex,unsigned wrap)
{
    const JgcTex *t=c->tex+tex;
    const unsigned char *palette=chars_texture_address(c,t,t->off_clut);
    unsigned prefix=char_sampler_hash(2166136261u,palette,32);
    unsigned count=sizeof char_sampler_rules/sizeof *char_sampler_rules,lo=0,hi=count;
    while(lo<hi){
        unsigned mid=lo+(hi-lo)/2;
        if(char_sampler_rules[mid].prefix<prefix)lo=mid+1;
        else hi=mid;
    }
    unsigned identity=0;
    for(;lo<count && char_sampler_rules[lo].prefix==prefix;lo++){
        const struct CharSamplerRule *rule=char_sampler_rules+lo;
        unsigned corrected=(wrap|rule->clamp)&~rule->repeat;
        if(rule->width!=t->w || rule->height!=t->h || corrected==wrap)continue;
        if(!identity){
            const unsigned char *pixels=chars_texture_address(c,t,t->off_pix);
            unsigned palette_hash=char_sampler_hash(prefix,palette+32,1024-32);
            identity=char_sampler_hash(palette_hash,pixels,(unsigned)t->w*t->h);
        }
        if(identity==rule->identity)return corrected;
    }
    return wrap;
}

static void prepare_char_samplers(Chars *c)
{
    if(!c->h->n_tex)return;
    if(!c->texture_metadata)c->texture_metadata=malloc(c->h->n_tex);
    unsigned char *samplers=char_sampler_memory(c);
    if(!samplers)return;
    memset(samplers,0,c->h->n_tex);
    for(unsigned i=0;i<c->h->n_batches;i++){
        const JgcBatch *b=c->batch+i;
        if((b->flags&4) || !b->n_idx || !b->n_vert || b->tex>=c->h->n_tex)continue;
        unsigned wrap=samplers[b->tex];
        if(!wrap)wrap=CHAR_SAMPLER_SEEN|CHAR_CLAMP_U|CHAR_CLAMP_V;
        if((b->flags&2048) || b->vert_off>c->h->n_verts || b->n_vert>c->h->n_verts-b->vert_off){
            samplers[b->tex]=CHAR_SAMPLER_SEEN|CHAR_SAMPLER_GENERATED;continue;
        }
        const unsigned char *v=chars_batch_vertices(c,b);
        for(unsigned j=0;j<b->n_vert && (wrap&(CHAR_CLAMP_U|CHAR_CLAMP_V));j++,v+=c->vert_stride){
            float uv[2];memcpy(uv,v,sizeof uv);
            if(!(uv[0]>=-1.f/32 && uv[0]<=1.f+1.f/32))wrap&=~CHAR_CLAMP_U;
            if(!(uv[1]>=-1.f/32 && uv[1]<=1.f+1.f/32))wrap&=~CHAR_CLAMP_V;
        }
        samplers[b->tex]=(unsigned char)wrap;
    }
    for(unsigned i=0;i<c->h->n_tex;i++){
        /* Masked model banks retain the directory for nonresident images. */
        if(c->texture_parts && !c->texture_parts[i]){samplers[i]=0;continue;}
        const JgcTex *t=c->tex+i;
        if(t->mip_layout) {
            /* Authored mip chains use geometry-derived wrap. Their native
               palette span, when present, is stored in the texture offsets. */
            samplers[i]&=CHAR_CLAMP_U|CHAR_CLAMP_V;
            continue;
        }
        if(samplers[i] && !(samplers[i]&CHAR_SAMPLER_GENERATED))
            samplers[i]=(unsigned char)char_authored_wrap(c,i,samplers[i]);
        const unsigned char *pixels=chars_texture_address(c,t,t->off_pix);
        unsigned blocks=image_clut_blocks(pixels,(unsigned)t->w*t->h);
        samplers[i]=(unsigned char)((samplers[i]&(CHAR_CLAMP_U|CHAR_CLAMP_V))|((32-blocks)<<2));
    }
}
