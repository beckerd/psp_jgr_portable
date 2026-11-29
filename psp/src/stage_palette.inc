/* A T8 texture only needs the palette prefix containing every pixel index
   it can sample. Scan immutable base/mip images once at load, including
   padding; no texture/palette edits and no scan in the frame loop. */
static const Stage *palette_owner;
static unsigned char palette_blocks[STAGE_TEXTURE_CACHE_SLOTS];
static unsigned palette_work[2];
static int palette_enabled=JGR_CITY_PALETTE_TRIM;
static int palette_requested=JGR_CITY_PALETTE_TRIM;
typedef char PaletteFits[(sizeof palette_blocks+sizeof palette_work+64<=STAGE_PALETTE_BYTES)?1:-1];
void stage_palette_mode(int enabled){palette_requested=!!enabled;}
void stage_palette_totals(unsigned out[2]){memcpy(out,palette_work,sizeof palette_work);}
static unsigned palette_max_index(const unsigned char *pixels,unsigned count,unsigned maximum)
{for(unsigned i=0;i<count;i++)if(pixels[i]>maximum)maximum=pixels[i];return maximum;}
static void stage_palette_prepare(const Stage *s)
{
    stage_chain_forget();
    palette_owner=NULL;memset(palette_blocks,0,sizeof palette_blocks);
    if(!s || !s->base)return;
    unsigned count=s->h->n_tex;if(count>STAGE_TEXTURE_CACHE_SLOTS)count=STAGE_TEXTURE_CACHE_SLOTS;
    for(unsigned i=0;i<count;i++) {
        if(s->texture_layout){palette_blocks[i]=(unsigned char)(s->texture_layout[i].palette_bytes/32);continue;}
        const JgsTex *t=s->tex+i;
        unsigned maximum=palette_max_index(texture_address(s,t,t->off_pix),(unsigned)t->w*t->h,0);
        /* Include resident mips even when currently disabled: the filter
           can be switched without loading a new bank. */
        unsigned slot=stage_mips.owner==s ? stage_mips.slot[i]:0;
        if(slot && !(slot==STAGE_MIP_SLOTS && stage_mips.awning)) {
            unsigned bytes=0;
            for(unsigned level=1;level<=stage_mips.levels[slot-1];level++)
                bytes+=stage_texture_image_bytes(t->w>>level,t->h>>level,0);
            maximum=palette_max_index(stage_mips.lower[slot-1],bytes,maximum);
        }
        if(grind_taxi_mips.owner==s && i>=2 && i<=3 && grind_taxi_mips.vans[i-2].pixels)
            maximum=8u*grind_taxi_mips.vans[i-2].clut_blocks-1;
        if(grind_taxi_mips.owner==s && i==grind_taxi_ad.texture && grind_taxi_mips.lower)
            maximum=palette_max_index(grind_taxi_mips.lower,stage_ad_bytes(s,&grind_taxi_ad),maximum);
        palette_blocks[i]=(unsigned char)(maximum/8+1);
    }
    palette_owner=s;
}
static unsigned stage_palette_count(const Stage *s,unsigned texture)
{
    if(s->texture_layout && !stage_water_texture(s,texture))return s->texture_layout[texture].palette_bytes/32;
    if(!palette_enabled)return 32;
    /* The water loader validates all sixteen frames against 32 entries. */
    if(stage_water_texture(s,texture))return 4;
    return palette_owner==s && texture<STAGE_TEXTURE_CACHE_SLOTS && palette_blocks[texture] ? palette_blocks[texture]:32;
}
static void stage_palette_record_blocks(const Stage *s,unsigned blocks)
{if(palette_owner==s){palette_work[0]++;palette_work[1]+=blocks*32;}}
static void stage_palette_record(const Stage *s,unsigned texture)
{stage_palette_record_blocks(s,stage_palette_count(s,texture));}
static void stage_palette_frame_begin(void)
{
    if(palette_enabled==palette_requested)return;
    palette_enabled=palette_requested;stage_chain_forget();
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    if(!command_owner)return;
    /* gfx_begin has fenced the previous list. Patch only the SDK's
       CLUT_LOAD (0xc4) argument, preserving all addresses and geometry.
       As in cache_commands, retire cached aliases before uncached writes. */
    sceKernelDcacheWritebackInvalidateRange(command_packets,sizeof command_packets);
    for(unsigned i=0;i<command_count;i++) {
        const JgsBatch *b=command_owner->batch+i;if(b->flags&JGS_B_NOTEX)continue;
        unsigned *packet=stage_command_writable(i);
        for(unsigned j=0;j<STAGE_COMMAND_PREFIX_WORDS;j++)if((packet[j]>>24)==0xc4)
            packet[j]=0xc4000000u|stage_palette_count(command_owner,b->tex);
    }
#ifdef __PSP__
    __asm__ volatile("sync" ::: "memory");
#endif
#endif
}
