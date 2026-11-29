#include "indexed_art_mips.h"

/* Grind Square's city sheets retain their original base images. These
   sheets have no authored mip levels on disc. Limit mixed storefront atlases
   to 64 or 32 so narrow neighboring nameplates keep separate samples. The
   two large printed advertisements on page 69 each occupy half a sheet. */
typedef struct {
    unsigned char texture, levels;
    unsigned base_key;
} StageAdPage;

static const StageAdPage grind_city_ads[]={
    /* Keep one half-size level for surfaces with fine directional detail.
       Distant facade pages can step down twice when their footprint allows. */
    {0,2,0x5790d498u},   /* grey concrete slab */
    {17,1,0x4b5c9f68u},  /* rooftop paving */
    {21,1,0xd0197731u}, {22,1,0xfa6ebffeu}, {23,1,0x34486aa8u}, /* reflections */
    {30,1,0x15608718u}, {32,1,0x6779dca0u}, /* blue metal and secondary wall */
    {41,2,0xc61945ebu}, {44,2,0x1a2c9a8du}, {47,2,0x6f801f5du}, /* brick and concrete */
    {51,1,0xf4eb1b2au}, {57,1,0xb65556b6u}, /* window strip and fine stone */
    {99,2,0xad3ba39au}, {101,2,0x64807e6bu}, /* distant window and wall panels */
    {11,2,0xb9617d7du}, {39,2,0xc44cecefu}, /* masonry and recessed windows */
    {10,1,0x8b8540a4u}, /* Grind Square Relay Day */
    {12,1,0x988562d6u}, {13,1,0xa56a0ee7u}, /* storefront fascias */
    {16,2,0x92359380u}, {19,2,0x4d1e2eb7u}, /* SMILES, Treasure Bank */
    {35,1,0x39c00726u}, {36,1,0x9f1d57abu}, /* shop marquee, Ooops! */
    {45,1,0x0dfc4facu}, {55,1,0x051b7796u}, /* Greek Cafe, MAX LONDON */
    {64,2,0xfd62f1cau}, /* red/white shop sign */
    {68,1,0xe564ee2cu}, {69,3,0xc8709165u}, /* billboard housing and fronts */
    {84,2,0x694b88e2u}, /* Amenity Plaza */
    {94,2,0x8a70ab4eu}, /* wall-mounted flag from the logo atlas */
};
static const StageAdPage grind_taxi_ad={5,3,0x3e93ec8cu}; /* four horizontal roof ads */

static unsigned stage_ad_bytes(const Stage *s,const StageAdPage *page)
{
    unsigned bytes=0;
    const JgsTex *t=s->tex+page->texture;
    int packed=s->texture_layout && s->texture_layout[page->texture].packed4==1;
    for(unsigned l=1;l<=page->levels;l++)
        bytes+=stage_texture_image_bytes(t->w>>l,t->h>>l,packed);
    return bytes;
}

static int stage_ad_source(const Stage *s,const StageAdPage *page)
{
    const JgsTex *t=s->tex+page->texture;
    if((t->w!=128 && t->w!=64) || t->h!=t->w || t->off_pix-t->off_clut!=1024)return 0;
    if(s->texture_layout){
        const StageTextureLayout *p=s->texture_layout+page->texture;
        /* Prepared-bank loading verifies this key against the JGS bytes. */
        return p->base_key==page->base_key && p->packed4<=1 && !p->levels;
    }
    return stage_mip_hash(texture_address(s,t,t->off_clut),1024+t->w*t->h)==page->base_key;
}

/* T4 packs adjacent horizontal texels into low/high nibbles before the
   16-byte GE swizzle. Each byte on a pair of rows supplies a 2x2 footprint. */
static void stage_half_t4(IndexedArtPalette *map,const unsigned char *src,
                          unsigned char *dst,unsigned width)
{
    unsigned half=width/2;
    unsigned stride=stage_texture_stride(width,1)/2;
    unsigned out_stride=stage_texture_stride(half,1)/2;
    memset(dst,0,stage_texture_image_bytes(half,half,1));
    for(unsigned y=0;y<half;y++)for(unsigned x=0;x<half;x++){
        const unsigned char *pair=src+indexed_art_offset(x,2*y,stride);
        unsigned index=indexed_art_average(map,pair[0]&15,pair[0]>>4,pair[16]&15,pair[16]>>4);
        dst[indexed_art_offset(x/2,y,out_stride)]|=(unsigned char)(index<<((x&1)*4));
    }
}

static unsigned stage_build_ad_mips(Stage *s,const StageAdPage *page,IndexedArtPalette *map,unsigned char *lower)
{
    const JgsTex *t=s->tex+page->texture;
    const unsigned char *src=texture_address(s,t,t->off_pix);
    indexed_art_palette(map,texture_address(s,t,t->off_clut),texture_palette_bytes(s,page->texture)/4);
    int packed=s->texture_layout && s->texture_layout[page->texture].packed4==1;
    unsigned bytes=0,w=t->w;
    for(unsigned l=1;l<=page->levels;l++){
        unsigned char *dst=lower+bytes;
        if(packed)stage_half_t4(map,src,dst,w);
        else indexed_art_half(map,src,dst,w);
        src=dst;w>>=1;bytes+=stage_texture_image_bytes(w,w,packed);
    }
    return bytes;
}

static void stage_prepare_van_pages(Stage *s,int love)
{
    GrindSourceRecord records[LOVE_SOURCE_MIP_COUNT];
    unsigned n=love ? LOVE_SOURCE_MIP_COUNT:GRIND_SOURCE_MIP_COUNT;
    FILE *f=source_mip_open(love ? LOVE_SOURCE_MIP_FILE:GRIND_SOURCE_MIP_FILE,
                            love ? "LSM1":"GSM1",records,n);
    if(!f)return;
    for(unsigned i=2;i<=3;i++){
        const JgsTex *t=s->tex+i;
        if(t->w!=128 || t->h!=128 || t->off_pix-t->off_clut!=1024)continue;
        GrindSourcePage *p=grind_taxi_mips.vans+(i-2);
        const unsigned char *pixels=texture_address(s,t,t->off_pix);
        if(s->texture_layout){
            const StageTextureLayout *layout=s->texture_layout+i;
            if(layout->packed4 || layout->levels)continue;
            /* The prepared bank verified this hash before trimming its palette. */
            source_mip_read_key(f,records,n,p,128,layout->base_key,pixels);
            if(p->clut_blocks*32u>layout->palette_bytes){free(p->pixels);memset(p,0,sizeof *p);}
        }else{
            unsigned key=grind_mip_hash(2166136261u,texture_address(s,t,t->off_clut),1024);
            key=grind_mip_hash(key,pixels,128*128);
            source_mip_read_key(f,records,n,p,128,key,pixels);
        }
        if(p->pixels)grind_taxi_mips.owner=s;
    }
    fclose(f);
}

void stage_prepare_love_vehicles(Stage *s)
{
    if(s->h && s->h->n_tex>3 && !grind_taxi_mips.owner)stage_prepare_van_pages(s,1);
}

static void stage_prepare_grind_ads(Stage *s)
{
    const JgsHeader *h=s->h;
    unsigned count=sizeof grind_city_ads/sizeof *grind_city_ads;
    const StageAdPage *pages=grind_city_ads;
    int taxi=h->n_tex==8 && h->n_obj==34 && h->n_batch==47;
    if(taxi){
        if(grind_taxi_mips.owner || stage_mip_hash(s->base,h->off_vert)!=0x636a6155u)return;
        stage_prepare_van_pages(s,0);
        count=1;pages=&grind_taxi_ad;
    }else{
        if((h->n_tex!=130 && h->n_tex!=132) || (stage_mips.owner && stage_mips.owner!=s) || stage_mips.ad_lower)return;
        if(!stage_mips.grind_bank){
            unsigned key=stage_mip_hash(s->base,h->off_vert);
            if(!((h->n_tex==130 && key==0xb5fff677u) || (h->n_tex==132 && key==0xbcc41b89u)))return;
        }
    }
    unsigned char eligible[sizeof grind_city_ads/sizeof *grind_city_ads]={0};
    unsigned bytes=0;
    for(unsigned i=0;i<count;i++)if((taxi || !stage_mips.slot[pages[i].texture]) && stage_ad_source(s,pages+i)){
        bytes+=stage_ad_bytes(s,pages+i);eligible[i]=1;
    }
    if(!bytes)return;
    unsigned char *lower=memalign(64,bytes);
    IndexedArtPalette *map=malloc(sizeof *map);
    if(!map || !lower){free(lower);free(map);return;}
    unsigned used=0;
    for(unsigned i=0;i<count;i++)if(eligible[i]){
        const StageAdPage *p=pages+i;
        unsigned amount=stage_build_ad_mips(s,p,map,lower+used);
        if(!taxi){
            unsigned slot=STAGE_MIP_SLOTS-i; /* authored directory has at most 132 entries */
            stage_mips.slot[p->texture]=(unsigned short)slot;
            stage_mips.levels[slot-1]=p->levels;
            stage_mips.lower[slot-1]=lower+used;
            stage_mips.bytes+=amount;stage_mips.count++;
        }
        used+=amount;
    }
    free(map);
    if(taxi){grind_taxi_mips.owner=s;grind_taxi_mips.lower=lower;}
    else {
        stage_mips.ad_lower=lower;stage_mips.owner=s;stage_mips.grind_bank=1;
        stage_mips.grind_bias_set=0;
    }
}
