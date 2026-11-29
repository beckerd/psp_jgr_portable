#include "ge_mip_image.h"
#include "shibuya_city_textures.h"
#include "grind_source_mips.h"
/* Authored city mips. JGM2 packs base and lower images losslessly into one
   allocation per texture, pinned in VRAM when useful and otherwise in RAM.
   JGM3 stores prepared chains, including alpha and swizzled sub-tile levels.
   JGM1/2 remain readable for existing optional sidecars. */
#define STAGE_MIP_BYTES (2u*1024u*1024u)
#define STAGE_MIP_SLOTS STAGE_TEXTURE_CACHE_SLOTS
/* Benten's narrow Cross Ball marquee repeats a 32-row pattern fifteen
   times. The 17 base colours and five box-filtered levels use 52 colours.
   Each small swizzled image occupies whole 16-byte by 8-row GE blocks. */
typedef struct {
    unsigned char clut[56][4];
    unsigned char lower[256+4*128];
} StageAwningMips;
typedef struct {
    /* JGM1/2: two lower T8 spans. JGM3: offset[0]/bytes[0] describes the
       entire prepared palette/base/mips; the second span is zero. */
    unsigned short texture,w,h,levels;
    unsigned base_key,offset[2],bytes[2],reserved;
} StageMipRecord;
typedef struct {
    SceUID fd;
    unsigned count,bytes,pixel_offset,compact,prepared;
    unsigned char *memory;
    StageMipRecord *record;
} StageMipPlan;
typedef struct {
    ShibuyaCityPage page[SHIBUYA_EXTRA_PAGES];
    const unsigned char *image[SHIBUYA_EXTRA_PAGES];
    unsigned area;
    unsigned char data[] __attribute__((aligned(64)));
} StageShibuyaPages;
static struct {
    const Stage *owner;
    unsigned count,bytes;
    unsigned grind_bank,grind_bias_set;
    unsigned short slot[STAGE_TEXTURE_CACHE_SLOTS];
    unsigned char levels[STAGE_MIP_SLOTS];
    const unsigned char *lower[STAGE_MIP_SLOTS]; /* contiguous swizzled levels */
    unsigned char *ad_lower;
    StageAwningMips *awning;
    StageShibuyaPages *shibuya;
} stage_mips;
/* Parked traffic is a separate Stage and can coexist with the city bank. */
static struct {const Stage *owner;unsigned char *lower;int biased;GrindSourcePage vans[2];} grind_taxi_mips;
static int stage_mipmaps_enabled=1;
void stage_set_mipmaps(int enabled){stage_mipmaps_enabled=!!enabled;}
void stage_mip_profile(unsigned out[2]){out[0]=stage_mips.count;out[1]=stage_mips.bytes;}
static int read_stage_part(SceUID fd,unsigned char *p,unsigned bytes);
static unsigned stage_mip_hash(const unsigned char *data,unsigned bytes)
{unsigned key=2166136261u;for(unsigned i=0;i<bytes;i++)key=(key^data[i])*16777619u;return key;}
static void stage_mip_forget(const Stage *s)
{
    if(stage_mips.owner==s) {
        free(stage_mips.awning);free(stage_mips.ad_lower);free(stage_mips.shibuya);
        memset(&stage_mips,0,sizeof stage_mips);
    }
    if(grind_taxi_mips.owner==s){
        for(unsigned i=0;i<2;i++)free(grind_taxi_mips.vans[i].pixels);
        free(grind_taxi_mips.lower);memset(&grind_taxi_mips,0,sizeof grind_taxi_mips);
    }
}
static unsigned stage_mip_slot(const Stage *s,unsigned texture)
{return stage_mipmaps_enabled && stage_mips.owner==s && texture<STAGE_TEXTURE_CACHE_SLOTS ? stage_mips.slot[texture]:0;}
static unsigned stage_area_override(const Stage *s,unsigned texture)
{
    return stage_mips.shibuya && stage_mips.owner==s ?
        shibuya_page_override(stage_mips.shibuya->area,texture):0;
}
/* A material bound from an area page needs its live image and palette even
   when its active page has no lower levels. A cached base prefix would draw
   the fixed bank's previous image. */
static int stage_live_texture_bind(const Stage *s,unsigned texture)
{return stage_mip_slot(s,texture) || stage_area_override(s,texture);}
static StageShibuyaPages *stage_read_shibuya_pages(SceUID fd,unsigned offset,unsigned bytes)
{
    ShibuyaCityPage pages[SHIBUYA_EXTRA_PAGES];
    if(bytes<sizeof pages || sceIoLseek(fd,offset,PSP_SEEK_SET)<0 ||
       read_stage_part(fd,(unsigned char *)pages,sizeof pages))return NULL;
    unsigned payload=bytes-sizeof pages,used=0;
    for(unsigned i=0;i<SHIBUYA_EXTRA_PAGES;i++){
        const StageTextureLayout *layout=&pages[i].layout;
        if(layout->levels!=(i ? 7:0) || layout->packed4>2 ||
           (layout->packed4==2 ? layout->palette_bytes!=0:
             (!layout->palette_bytes || layout->palette_bytes>1024 || (layout->palette_bytes&31))) ||
           (layout->packed4==1 && layout->palette_bytes!=64) ||
           pages[i].bytes!=stage_texture_storage(layout,SHIBUYA_PAGE_WIDTH,SHIBUYA_PAGE_WIDTH) ||
           pages[i].bytes>payload-used)return NULL;
        used+=pages[i].bytes;
    }
    if(used!=payload)return NULL;
    StageShibuyaPages *result=memalign(64,sizeof *result+payload);
    if(!result)return NULL;
    if(read_stage_part(fd,result->data,payload)){free(result);return NULL;}
    memcpy(result->page,pages,sizeof pages);result->area=1;used=0;
    for(unsigned i=0;i<SHIBUYA_EXTRA_PAGES;i++){result->image[i]=result->data+used;used+=pages[i].bytes;}
    return result;
}
static void stage_mip_close(StageMipPlan *plan)
{if(plan->fd>=0)sceIoClose(plan->fd);free(plan->record);plan->record=NULL;plan->fd=-1;}
static void stage_mip_open_file(StageMipPlan *plan,Stage *s,const char *path,
                                void *memory,unsigned capacity,int love)
{
    SceUID fd=sceIoOpen(path,PSP_O_RDONLY,0777);
    if(fd<0)return;
    unsigned h[8];StageTextureLayout *layout=NULL;SceOff size=sceIoLseek(fd,0,PSP_SEEK_END);
    StageShibuyaPages *area_pages=NULL;
    unsigned file_limit=love ? SHIBUYA_JGM_BYTES+STAGE_MIP_SLOTS*40u+4u*128u*1024u:
                              STAGE_MIP_BYTES+32u+STAGE_MIP_SLOTS*40u;
    if(size<32 || size>file_limit ||
       sceIoLseek(fd,0,PSP_SEEK_SET)<0 || read_stage_part(fd,(unsigned char *)h,32))goto invalid;
    int shibuya=!memcmp(h,"JGM4",4);
    int prepared=shibuya || !memcmp(h,"JGM3",4),compact=prepared || !memcmp(h,"JGM2",4);
    unsigned budget=shibuya ? SHIBUYA_JGM_BYTES:STAGE_MIP_BYTES;
    if(shibuya!=love || (shibuya && (h[1]!=SHIBUYA_CITY_METADATA || h[2]!=253)))goto invalid;
    if((!compact && memcmp(h,"JGM1",4)) || h[1]!=stage_mip_hash(s->base,s->h->off_vert) ||
       h[2]!=s->h->n_tex || h[2]>STAGE_TEXTURE_CACHE_SLOTS || !h[3] || h[3]>STAGE_MIP_SLOTS || !h[4] || h[4]>budget ||
       (!compact && (h[3]>16 || h[4]>32768u)) ||
       (h[4]&15) || h[5]!=32+(compact ? h[2]*8:0) || h[6]!=h[5]+h[3]*32 || h[7]!=(unsigned)size || (shibuya ? h[6]+h[4]>=h[7]:h[6]+h[4]!=h[7]))goto invalid;
    if(compact) {
        layout=calloc(h[2],sizeof *layout);if(!layout)goto invalid;
        if(read_stage_part(fd,(unsigned char *)layout,h[2]*8))goto invalid;
        for(unsigned i=0;i<h[2];i++) {
            const StageTextureLayout *p=layout+i;const JgsTex *t=s->tex+i;
            if(p->palette_bytes>1024 || (p->palette_bytes&31) || p->packed4>(prepared ? 2:1) ||
               (p->packed4==2 ? (p->palette_bytes!=0 || !p->levels):!p->palette_bytes) ||
               (p->packed4==1 && p->palette_bytes!=64) ||
               (prepared ? p->levels>7:(p->levels && (p->levels!=2 || t->w<64 || t->h<32))) ||
               t->w<16 || t->h<8 || t->w>512 || t->h>512 || (t->w&(t->w-1)) || (t->h&(t->h-1)))goto invalid;
        }
    }
    plan->record=calloc(h[3],sizeof *plan->record);if(!plan->record)goto invalid;
    if(read_stage_part(fd,(unsigned char *)plan->record,h[3]*32))goto invalid;
    unsigned used=0;unsigned char seen[STAGE_TEXTURE_CACHE_SLOTS]={0};
    for(unsigned i=0;i<h[3];i++) {
        const StageMipRecord *r=plan->record+i;
        if(r->texture>=s->h->n_tex || r->texture>=STAGE_TEXTURE_CACHE_SLOTS || seen[r->texture] ||
           (compact && (layout[r->texture].levels!=r->levels || layout[r->texture].base_key!=r->base_key)) ||
           (prepared ? !r->levels:r->levels!=2) || r->reserved || r->w<(shibuya ? 16:prepared ? 32:64) || r->h<(shibuya ? 16:32) || r->w>512 || r->h>512 ||
           (r->w&(r->w-1)) || (r->h&(r->h-1)))goto invalid;
        const JgsTex *t=s->tex+r->texture;
        if(prepared) {
            /* Older JGM3 writers stop at 8x8. Full chains stop at 1x1
               or the GE's seventh lower level, whichever comes first. */
            unsigned last=r->w>>r->levels;
            if(t->w!=r->w || t->h!=r->h || t->off_pix!=t->off_clut+1024 ||
               r->w!=r->h || !last || (last!=8 && last!=1 && r->levels!=7) ||
               r->offset[0]!=used || r->offset[1] || r->bytes[1] ||
               r->bytes[0]!=stage_texture_storage(layout+r->texture,r->w,r->h) ||
               used>h[4] || r->bytes[0]>h[4]-used)goto invalid;
            used+=r->bytes[0];seen[r->texture]=1;continue;
        }
        if(t->w!=r->w || t->h!=r->h || (t->flags&JGS_TEX_ALPHA) || t->off_pix!=t->off_clut+1024 ||
           r->offset[0]!=used || r->bytes[0]!=(unsigned)r->w*r->h/4 ||
           r->offset[1]!=r->offset[0]+r->bytes[0] || r->bytes[1]!=(unsigned)r->w*r->h/16 ||
           r->offset[1]>h[4] || r->bytes[1]>h[4]-r->offset[1])goto invalid;
        used=r->offset[1]+r->bytes[1];seen[r->texture]=1;
    }
    if(used!=h[4])goto invalid;
    if(compact)for(unsigned i=0;i<h[2];i++)if((layout[i].levels!=0)!=seen[i])goto invalid;
    if(shibuya){
        unsigned end=h[6]+h[4];
        area_pages=stage_read_shibuya_pages(fd,end,h[7]-end);
        if(!area_pages)goto invalid;
    }
    plan->fd=fd;plan->count=h[3];plan->bytes=h[4];plan->pixel_offset=h[6];
    plan->compact=(unsigned)compact;plan->prepared=(unsigned)prepared;s->texture_layout=layout;
    if(!compact)plan->memory=(unsigned char *)memory+(capacity&~15u)-plan->bytes;
    if(stage_mips.owner) {
        if(stage_mips.awning || stage_mips.ad_lower || stage_mips.shibuya)gfx_wait_idle();
        stage_mip_forget(stage_mips.owner);
    }
    stage_mips.owner=s;stage_mips.shibuya=area_pages;
    stage_mips.grind_bank=prepared &&
        ((h[1]==0xb5fff677u && h[2]==130) || (h[1]==0xbcc41b89u && h[2]==132)) &&
        layout[52].base_key==0x95f684c9u && layout[52].levels;
    return;
invalid:
    free(layout);free(plan->record);plan->record=NULL;
    sceIoClose(fd);plan->count=plan->bytes=0;
}
static void stage_mip_open(StageMipPlan *plan,Stage *s,const char *jgs_path,
                           void *memory,unsigned capacity,int love)
{
    memset(plan,0,sizeof *plan);plan->fd=-1;
    if(!memory || capacity<32768u || !jgs_path)return;
    char path[256];
    size_t length=strlen(jgs_path);
    if(length<4 || length>=sizeof path || strcmp(jgs_path+length-4,".jgs"))return;
    memcpy(path,jgs_path,length+1);
    if(love){
        char *slash=strrchr(path,'/'),*name=slash ? slash+1:path;
        if((size_t)(name-path)+sizeof "love_city.jgm"<=sizeof path){
            strcpy(name,"love_city.jgm");
            stage_mip_open_file(plan,s,path,memory,capacity,1);
            if(plan->fd>=0)return;
            memcpy(path,jgs_path,length+1);
        }
    }
    memcpy(path+length-3,"jgm",3);
    stage_mip_open_file(plan,s,path,memory,capacity,0);
}

/* Hash the palette and base pixels while they are already in the load buffer.
   A stale optional sidecar can never attach mips to a different palette. */
static void stage_mip_load_texture(StageMipPlan *plan,unsigned texture,
                                   const unsigned char *data,unsigned bytes)
{
    if(plan->fd<0)return;
    for(unsigned i=0;i<plan->count;i++) {
        const StageMipRecord *r=plan->record+i;
        if(r->texture!=texture || r->base_key!=stage_mip_hash(data,bytes))continue;
        unsigned words[128] __attribute__((aligned(16)));
        if(sceIoLseek(plan->fd,plan->pixel_offset+r->offset[0],PSP_SEEK_SET)<0)return;
        unsigned total=r->bytes[0]+r->bytes[1];
        volatile unsigned *dest=(volatile unsigned *)(plan->memory+r->offset[0]);
        for(unsigned at=0;at<total;) {
            unsigned chunk=total-at;if(chunk>sizeof words)chunk=sizeof words;
            if(read_stage_part(plan->fd,(unsigned char *)words,chunk))return;
            for(unsigned j=0;j<chunk/4;j++)dest[at/4+j]=words[j];
            at+=chunk;
        }
        stage_mips.slot[texture]=(unsigned short)(i+1);stage_mips.levels[i]=2;
        stage_mips.lower[i]=plan->memory+r->offset[0];
        stage_mips.count++;stage_mips.bytes+=total;
        return;
    }
}
static void stage_prepare_benten_awning(Stage *s)
{
    const unsigned texture=10;
    if(s->h->n_tex!=262 || s->h->n_obj!=2160 || s->h->n_batch!=3522 ||
       (stage_mips.owner && stage_mips.owner!=s) || stage_mips.slot[texture])return;
    const JgsTex *t=s->tex+texture;
    if(t->w!=32 || t->h!=32 || t->flags ||
       (s->texture_layout && (s->texture_layout[texture].packed4 ||
                              s->texture_layout[texture].palette_bytes<96)) ||
       stage_mip_hash(s->base,s->h->off_vert)!=0xe9eefc31u)return;
    const unsigned char *base=texture_address(s,t,t->off_pix);
    const unsigned char *palette=texture_address(s,t,t->off_clut);
    if(stage_mip_hash(base,1024)!=0x5095606du || stage_mip_hash(palette,96)!=0x0e73bcb5u)return;
    StageAwningMips *m=memalign(64,sizeof *m);
    if(!m)return;
    memset(m->clut,0,sizeof m->clut);
    memcpy(m->clut,palette,17*4);
    unsigned used=17,offset=0;
    /* This bank has at most 262 authored slots. Its last directory slot
       is free, so all draw and cache paths can treat this as a regular mip. */
    const unsigned index=STAGE_MIP_SLOTS-1;
    for(unsigned level=1;level<=5;level++) {
        unsigned rows=32>>level,span=1u<<level,bytes=rows==16 ? 256:128;
        unsigned char *image=m->lower+offset;
        memset(image,0,bytes);
        for(unsigned y=0;y<rows;y++)for(unsigned x=0;x<rows;x++) {
            unsigned sum[4]={0};
            for(unsigned j=0;j<span;j++)for(unsigned i=0;i<span;i++) {
                unsigned sy=y*span+j,sx=x*span+i;
                unsigned pixel=base[(sy/8)*256+(sx/16)*128+(sy%8)*16+sx%16];
                for(unsigned c=0;c<4;c++)sum[c]+=palette[pixel*4+c];
            }
            unsigned char colour[4];
            unsigned samples=span*span;
            for(unsigned c=0;c<4;c++)colour[c]=(unsigned char)((sum[c]+samples/2)/samples);
            unsigned index=0;
            while(index<used && memcmp(m->clut[index],colour,4))index++;
            if(index==used) {
                if(used>=sizeof m->clut/sizeof m->clut[0]){free(m);return;}
                memcpy(m->clut[used++],colour,4);
            }
            image[y*16+x]=(unsigned char)index;
        }
        offset+=bytes;
    }
    stage_mips.owner=s;
    stage_mips.awning=m;
    stage_mips.lower[index]=m->lower;
    stage_mips.slot[texture]=(unsigned short)(index+1);
    stage_mips.levels[index]=5;
    stage_mips.count++;
    stage_mips.bytes+=sizeof m->lower;
}

#include "stage_grind_ad_mips.inc"

static void stage_mip_state(Stage *s,unsigned texture,const unsigned char **clut,unsigned *blocks)
{
    int taxi=grind_taxi_mips.owner==s;
    if(stage_mips.owner!=s && !taxi)return;
    unsigned slot=stage_mip_slot(s,texture);
    if(stage_water_texture(s,texture))slot=0;
    int packed4=s->texture_layout ? s->texture_layout[texture].packed4:0;
    if(stage_water_texture(s,texture))packed4=0;
    unsigned levels=slot ? stage_mips.levels[slot-1]:0;
    const GrindSourcePage *van=taxi && texture>=2 && texture<=3 ? grind_taxi_mips.vans+(texture-2):NULL;
    if(taxi && stage_mipmaps_enabled && ((van && van->pixels) || (texture==grind_taxi_ad.texture && grind_taxi_mips.lower))){
        levels=van ? van->levels:grind_taxi_ad.levels;
        sceGuTexLevelMode(GU_TEXTURE_AUTO,van ? GRIND_MIP_BIAS:GRIND_TAXI_ROOF_BIAS);
        grind_taxi_mips.biased=1;stage_mips.grind_bias_set=0;
    }
    if(slot && stage_mips.grind_bank && !stage_mips.grind_bias_set) {
        sceGuTexLevelMode(GU_TEXTURE_AUTO,savings_probe_city_mip_bias(GRIND_MIP_BIAS));
        stage_mips.grind_bias_set=1;
    }
    sceGuTexMode(packed4==2 ? GU_PSM_8888:packed4==1 ? GU_PSM_T4:GU_PSM_T8,levels,0,1);
    int filter=levels ? GU_LINEAR_MIPMAP_NEAREST:GU_LINEAR;
    if(slot==STAGE_MIP_SLOTS && stage_mips.awning) {
        filter=GU_LINEAR_MIPMAP_LINEAR;
        *clut=stage_mips.awning->clut[0];
        *blocks=sizeof stage_mips.awning->clut/32;
    }
    sceGuTexFilter(filter,GU_LINEAR);
    if(levels) {
        const JgsTex *t=s->tex+texture;
        const unsigned char *pixels=van ? van->pixels:taxi ? grind_taxi_mips.lower:stage_mips.lower[slot-1];
        for(unsigned level=1;level<=levels;level++) {
            unsigned w=t->w>>level,h=t->h>>level;
            /* bind_tex sets the base image and flushes after all lower levels. */
            ge_mip_image(level,w,h,stage_texture_stride(w,packed4),pixels);
            pixels+=stage_texture_image_bytes(w,h,packed4);
        }
    }
}

static void stage_end_taxi_sampler(const Stage *s)
{
    if(grind_taxi_mips.owner==s && grind_taxi_mips.biased){
        sceGuTexLevelMode(GU_TEXTURE_AUTO,0.f);
        grind_taxi_mips.biased=0;
    }
}
