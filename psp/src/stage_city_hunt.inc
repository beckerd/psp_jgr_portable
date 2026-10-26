/* Diagnostic-only masks at both submission entrances: cached packets and
   clipped/indexed batches. Preparation, material commands and geometry run.
   Only the main city draw owns this scope; later props using Stage do not. */
#include "city_hunt.h"
#if JGR_CITY_HUNT
#ifdef JGR_STAGE_GROUPING
#error "CITY_HUNT requires the ordinary ordered city renderer"
#endif
static struct {
    const Stage *owner;const unsigned char *base;
    unsigned char seen[HUNT_BATCHES/8];
    unsigned collect,ready,drawing,kind,material,low,high;
    unsigned selected,indices,total,overflow;
} city_hunt_stage;
static unsigned stage_city_hunt_key(const Stage *s,const JgsBatch *b)
{return (unsigned)stage_batch_alpha(s,b)*HUNT_TEXTURES+((b->flags&JGS_B_NOTEX) ? HUNT_TEXTURES-1:b->tex);}
void stage_city_hunt_begin(const Stage *s)
{memset(&city_hunt_stage,0,sizeof city_hunt_stage);city_hunt_stage.owner=s;city_hunt_stage.base=s->base;city_hunt_stage.collect=1;}
void stage_city_hunt_end(void)
{city_hunt_stage.owner=NULL;city_hunt_stage.drawing=0;gfx_raster_override(0);}
void stage_city_hunt_select(unsigned kind,unsigned material,unsigned low,unsigned high)
{city_hunt_stage.kind=kind;city_hunt_stage.material=material;city_hunt_stage.low=low;city_hunt_stage.high=high;}
static void stage_city_hunt_draw_begin(const Stage *s)
{
    city_hunt_stage.drawing=city_hunt_stage.owner==s && city_hunt_stage.base==s->base;
    city_hunt_stage.selected=city_hunt_stage.indices=city_hunt_stage.total=0;
}
static void stage_city_hunt_visit(const Stage *s,const JgsBatch *b)
{
    if(!city_hunt_stage.drawing)return;
    unsigned index=(unsigned)(b-s->batch),key=stage_city_hunt_key(s,b);
    if(index>=HUNT_BATCHES || (!(b->flags&JGS_B_NOTEX) && b->tex>=HUNT_TEXTURES-1)) {
        city_hunt_stage.overflow=1;gfx_raster_override(0);return;
    }
    if(city_hunt_stage.collect)city_hunt_stage.seen[index/8]|=1u<<(index&7);
    unsigned masked=city_hunt_matches(city_hunt_stage.kind,city_hunt_stage.material,
        city_hunt_stage.low,city_hunt_stage.high,index,key);
    city_hunt_stage.total++;
    if(masked){city_hunt_stage.selected++;city_hunt_stage.indices+=b->n_idx;}
    gfx_raster_override(masked);
}
static void stage_city_hunt_draw_end(void)
{
    if(!city_hunt_stage.drawing)return;
    city_hunt_stage.collect=0;city_hunt_stage.ready=1;city_hunt_stage.drawing=0;
    gfx_raster_override(0);
}
void stage_city_hunt_frame(unsigned out[4])
{out[0]=city_hunt_stage.selected;out[1]=city_hunt_stage.indices;out[2]=city_hunt_stage.total;out[3]=city_hunt_stage.overflow || !city_hunt_stage.ready;}
unsigned stage_city_hunt_partition(unsigned kind,unsigned material,unsigned low,unsigned high,unsigned *cut)
{
    const Stage *s=city_hunt_stage.owner;
    if(!s || !city_hunt_stage.ready || city_hunt_stage.overflow)return 0;
    unsigned char keys[HUNT_TEXTURES*2]={0};unsigned count=0;
    for(unsigned b=0;b<s->h->n_batch && b<HUNT_BATCHES;b++)if(city_hunt_stage.seen[b/8]&(1u<<(b&7))) {
        unsigned key=stage_city_hunt_key(s,s->batch+b);
        if(!city_hunt_matches(kind,material,low,high,b,key))continue;
        if(kind==HUNT_MATERIAL){if(!keys[key]){keys[key]=1;count++;}}else count++;
    }
    if(!count)return 0;
    unsigned rank=count==1 ? 1:count/2,at=0;
    if(kind==HUNT_MATERIAL) {
        for(unsigned k=0;k<HUNT_TEXTURES*2;k++)if(keys[k] && ++at==rank){*cut=k;break;}
    } else for(unsigned b=0;b<s->h->n_batch && b<HUNT_BATCHES;b++)if(city_hunt_stage.seen[b/8]&(1u<<(b&7))) {
        if(city_hunt_matches(kind,material,low,high,b,stage_city_hunt_key(s,s->batch+b)) && ++at==rank){*cut=b;break;}
    }
    return count;
}
void stage_city_hunt_dump(const Stage *s,FILE *out)
{
    fprintf(out,"CITY_INVENTORY ready=%u overflow=%u mip_textures=%u mip_bytes=%u pinned_textures=%u pinned_bytes=%u\n",
        city_hunt_stage.ready,city_hunt_stage.overflow,stage_mips.owner==s ? stage_mips.count:0,
        stage_mips.owner==s ? stage_mips.bytes:0,texture_owner==s ? texture_count:0,texture_owner==s ? texture_bytes:0);
    for(unsigned b=0;b<s->h->n_batch && b<HUNT_BATCHES;b++)if(city_hunt_stage.seen[b/8]&(1u<<(b&7))) {
        const JgsBatch *batch=s->batch+b;unsigned key=stage_city_hunt_key(s,batch),tex=key%HUNT_TEXTURES;
        const JgsTex *t=tex<STAGE_TEXTURE_CACHE_SLOTS && tex<s->h->n_tex ? s->tex+tex:NULL;
        fprintf(out,"CITY_BATCH id=%u material=%u texture=%u pass=%u flags=%u indices=%u vertices=%u width=%u height=%u texture_flags=%u pinned=%u mip_slot=%u\n",
            b,key,tex,key/HUNT_TEXTURES,batch->flags,batch->n_idx,batch->n_vert,t ? t->w:0,t ? t->h:0,t ? t->flags:0,
            t && texture_owner==s && texture_pixels[tex]!=NULL,t ? stage_mip_slot(s,tex):0);
        for(unsigned o=0;o<s->h->n_obj;o++)if(b>=s->obj[o].first_batch && b-s->obj[o].first_batch<s->obj[o].n_batch)
            fprintf(out,"CITY_OWNER batch=%u object=%u flags=%u center=%.9g,%.9g,%.9g radius=%.9g\n",b,o,s->obj[o].flags,s->obj[o].cx,s->obj[o].cy,s->obj[o].cz,s->obj[o].r);
    }
}
#else
#define stage_city_hunt_draw_begin(s) ((void)0)
#define stage_city_hunt_draw_end() ((void)0)
#define stage_city_hunt_visit(s,b) ((void)0)
#endif
