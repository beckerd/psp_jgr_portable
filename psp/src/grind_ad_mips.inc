#include "indexed_art_mips.h"
#include "grind_source_mips.h"

/* These are the poster, lettering and video artwork pages in the original
   sign bank, plus the two dot masks used on their lit faces. Hardware
   and existing authored chains use their
   normal material path. The model bytes distinguish the two bank layouts. */
static int grind_sign_source_binding(unsigned binding)
{
    return binding==0x12674337u || binding==0xa2914cebu ||
           binding==0x8822c78fu || binding==0x541a52efu ||
           binding==0x2faf0428u || binding==0xa676e048u;
}

typedef GrindSourcePage GrindAdPage;
struct GrindAdMips {
    const Chars *bank;
    GrindAdPage pages[50];
};
static const GrindAdMips *active_ad_mips;

GrindAdMips *grind_ad_mips_create(const Chars *c,unsigned binding)
{
    static const unsigned char artwork[]={4,5,7,8,9,10,11,13,18,19,20,23,25,27,32,34,36,37,38,39,42,45};
    if(c->h->n_tex!=50 || !grind_sign_source_binding(binding))return NULL;
    GrindAdMips *m=calloc(1,sizeof *m);
    if(!m)return NULL;
    IndexedArtPalette *map=malloc(sizeof *map);
    if(!map){free(m);return NULL;}
    m->bank=c;
    unsigned count=0,total=0;
    for(unsigned i=0;i<sizeof artwork;i++){
        unsigned slot=artwork[i];
        const JgcTex *t=c->tex+slot;
        int dots=slot==37 || slot==38;
        if(t->mip_layout || t->w!=t->h ||
           (dots ? t->w!=16:(t->w!=128 && t->w!=256 && t->w!=512)))continue;
        /* The far GRIND SQUARE title occupies only 53x31 texels on page
           11. Stop at quarter resolution to keep its outlines distinct. */
        unsigned levels=(slot==11 || dots) ? 2:3;
        unsigned bytes=0;
        for(unsigned l=1;l<=levels;l++)bytes+=model_mip_image_bytes(t->w>>l,MODEL_MIP_INDEXED);
        unsigned char *storage=memalign(64,bytes);
        if(!storage)continue;
        const unsigned char *src=chars_texture_address(c,t,t->off_pix);
        /* A bank without sampler metadata defaults to all 256 entries.
           Use the actual page range in either layout so padding never
           changes nearest-color choices or costs extra CLUT uploads. */
        unsigned blocks=image_clut_blocks(src,t->w*t->h);
        indexed_art_palette(map,chars_texture_address(c,t,t->off_clut),8u*blocks);
        unsigned char *dst=storage;
        unsigned w=t->w;
        for(unsigned l=1;l<=levels;l++){
            asset_progress();
            indexed_art_half(map,src,dst,w);
            w/=2;src=dst;dst+=model_mip_image_bytes(w,MODEL_MIP_INDEXED);
        }
#ifdef __PSP__
        sceKernelDcacheWritebackRange(storage,bytes);
#endif
        m->pages[slot]=(GrindAdPage){storage,levels,blocks,0};
        count++;total+=bytes;
    }
    free(map);
    printf("GRIND_AD_MIPS pages=%u bytes=%u\n",count,total);
    return m;
}

/* Called after chars_free() fences the last GE list that could sample it. */
void grind_ad_mips_free(GrindAdMips *m)
{
    if(!m)return;
    if(active_ad_mips==m)active_ad_mips=NULL;
    for(unsigned i=0;i<50;i++)free(m->pages[i].pixels);
    free(m);
}

static void grind_ad_bind(const Chars *c,unsigned slot,const GrindAdPage *p)
{
    const JgcTex *t=c->tex+slot;
    unsigned w=t->w;
    sceGuClutLoad(p->clut_blocks,chars_texture_address(c,t,t->off_clut));
    ge_mip_image(0,w,w,w,chars_texture_address(c,t,t->off_pix));
    const unsigned char *pixels=p->pixels;
    for(unsigned l=1;l<=p->levels;l++){
        w/=2;
        unsigned stride=model_mip_image_stride(w,MODEL_MIP_INDEXED);
        if(l==p->levels)sceGuTexImage(l,w,w,stride,pixels);
        else ge_mip_image(l,w,w,stride,pixels);
        pixels+=model_mip_image_bytes(w,MODEL_MIP_INDEXED);
    }
}

static void chars_grind_free_source_pages(Chars *c)
{
    if(!c->grind_mips)return;
    for(unsigned i=0;i<c->h->n_tex;i++)free(c->grind_mips[i].pixels);
    free(c->grind_mips);c->grind_mips=NULL;
}

void chars_grind_source_pages(Chars *c,int enabled)
{
    if(!c->h || !c->h->n_tex)return;
    if(!enabled){
        if(c->grind_mips){gfx_wait_idle();chars_grind_free_source_pages(c);}
        return;
    }
    if(c->grind_mips)return;
    GrindSourceHeader h;
    FILE *f=grind_source_open(&h);
    if(!f)return;
    GrindSourcePage *pages=calloc(c->h->n_tex,sizeof *pages);
    unsigned count=0;
    if(pages)for(unsigned i=0;i<c->h->n_tex;i++){
        const JgcTex *t=c->tex+i;
        if((c->texture_parts && !c->texture_parts[i]) || t->mip_layout || t->w!=t->h ||
           (t->w!=64 && t->w!=128 && t->w!=256) || t->off_pix-t->off_clut!=1024)continue;
        count+=grind_source_read(f,&h,pages+i,t->w,chars_texture_address(c,t,t->off_clut),
                                 chars_texture_address(c,t,t->off_pix));
    }
    fclose(f);
    if(count)c->grind_mips=pages;
    else free(pages);
}
