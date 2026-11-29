/* BLD 5 and 157 mirror U on Shibuya's 64x64 window atlas. Their source
   triangles cross the mirror edge. The GE can repeat a two-tile image
   with half-scale U, preserving the native interpolation and LOD gradient.
   BLD 134 and 160 share the atlas but use the ordinary image. */
enum { SHIBUYA_WINDOW=105, SHIBUYA_WINDOW_BINDING=511 };
static struct {
    const Stage *owner;
    unsigned char *pixels;
    unsigned levels,format;
} shibuya_window;

static void stage_shibuya_window_forget(const Stage *s)
{
    if(shibuya_window.owner==s){
        free(shibuya_window.pixels);
        memset(&shibuya_window,0,sizeof shibuya_window);
    }
}

static unsigned stage_window_texel(unsigned x,unsigned y,unsigned stride,unsigned texel_bytes)
{
    unsigned bx=x*texel_bytes;
    return (y/8)*stride*texel_bytes*8+(bx/16)*128+(y%8)*16+bx%16;
}

static void stage_prepare_shibuya_window(Stage *s,unsigned key)
{
    if(key!=0xcc6c6791u || s->h->n_tex!=253 || stage_mips.owner!=s || !stage_mips.shibuya)return;
    const JgsTex *t=s->tex+SHIBUYA_WINDOW;
    unsigned format=s->texture_layout ? s->texture_layout[SHIBUYA_WINDOW].packed4:0;
    /* The original base alone uses more than sixteen colours. */
    if(t->w!=64 || t->h!=64 || (format!=0 && format!=2))return;
    unsigned slot=stage_mips.owner==s ? stage_mips.slot[SHIBUYA_WINDOW]:0;
    unsigned levels=slot ? stage_mips.levels[slot-1]:0;
    if(levels>6)return;
    unsigned total=0;
    for(unsigned l=0;l<=levels;l++)total+=stage_texture_image_bytes(128u>>l,64u>>l,format);
    unsigned char *pixels=memalign(64,total);
    if(!pixels)return;
    memset(pixels,0,total);
    const unsigned char *src=texture_address(s,t,t->off_pix);
    unsigned bytes=format==2 ? 4:1;
    unsigned char *dst=pixels;
    for(unsigned l=0;l<=levels;l++){
        unsigned w=64u>>l,source_stride=stage_texture_stride(w,format);
        unsigned stride=stage_texture_stride(2*w,format);
        for(unsigned y=0;y<w;y++)for(unsigned x=0;x<2*w;x++){
            unsigned from=x<w ? x:2*w-1-x;
            memcpy(dst+stage_window_texel(x,y,stride,bytes),
                   src+stage_window_texel(from,y,source_stride,bytes),bytes);
        }
        dst+=stage_texture_image_bytes(2*w,w,format);
        if(l<levels)src=l ? src+stage_texture_image_bytes(w,w,format):stage_mips.lower[slot-1];
    }
#ifdef __PSP__
    sceKernelDcacheWritebackRange(pixels,total);
#endif
    shibuya_window.owner=s;shibuya_window.pixels=pixels;
    shibuya_window.levels=levels;shibuya_window.format=format;
}

static int stage_shibuya_window_batch(const Stage *s,const JgsBatch *b)
{
    if(b->tex!=SHIBUYA_WINDOW || shibuya_window.owner!=s)return 0;
    unsigned i=(unsigned)(b-s->batch);
    return i<=8 || i==1126 || (i>=2780 && i<=2786) || i==3670;
}

static void stage_bind_shibuya_window(Stage *s)
{
    const JgsTex *t=s->tex+SHIBUYA_WINDOW;
    unsigned levels=stage_mipmaps_enabled ? shibuya_window.levels:0;
    unsigned format=shibuya_window.format;
    unsigned blocks=texture_palette_bytes(s,SHIBUYA_WINDOW) ? stage_palette_count(s,SHIBUYA_WINDOW):0;
    if(blocks)sceGuClutLoad(blocks,texture_address(s,t,t->off_clut));
    stage_palette_record_blocks(s,blocks);
    sceGuTexMode(format==2 ? GU_PSM_8888:GU_PSM_T8,levels,0,1);
    sceGuTexFilter(levels ? GU_LINEAR_MIPMAP_NEAREST:GU_LINEAR,GU_LINEAR);
    const unsigned char *pixels=shibuya_window.pixels;
    for(unsigned l=1;l<=levels;l++){
        unsigned w=64u>>l;
        pixels+=stage_texture_image_bytes(4*w,2*w,format);
        ge_mip_image(l,2*w,w,stage_texture_stride(2*w,format),pixels);
    }
    sceGuTexImage(0,128,64,128,shibuya_window.pixels);
    s->texswitch++;texture_misses++;
}
