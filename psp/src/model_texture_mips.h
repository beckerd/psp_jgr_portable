#ifndef MODEL_TEXTURE_MIPS_H
#define MODEL_TEXTURE_MIPS_H

/* JGC's layout word is zero for a single legacy T8 image. A source mip
   chain records the 16-bit color format and number of lower levels. An
   indexed chain has one shared native-color palette before its T8 images. */
enum { MODEL_MIP_5551=1, MODEL_MIP_5650=2, MODEL_MIP_4444=3, MODEL_MIP_INDEXED=0x40 };

static inline unsigned model_mip_stride(unsigned width)
{return width<8 ? 8:width;}

static inline unsigned model_mip_level_bytes(unsigned width)
{unsigned padded=model_mip_stride(width);return padded*padded*2;}

static inline unsigned model_mip_image_stride(unsigned width,unsigned layout)
{return layout&MODEL_MIP_INDEXED ? (width<16 ? 16:width):model_mip_stride(width);}

static inline unsigned model_mip_image_bytes(unsigned width,unsigned layout)
{return layout&MODEL_MIP_INDEXED ? model_mip_image_stride(width,layout)*(width<8 ? 8:width):model_mip_level_bytes(width);}

/* The two absolute JGC offsets delimit the 16-bit palette in 32-byte
   GE upload blocks. Direct-color chains have coincident offsets. */
static inline int model_mip_palette_valid(unsigned layout,unsigned clut,unsigned pixels)
{
    if(pixels<clut)return 0;
    unsigned bytes=pixels-clut;
    return layout&MODEL_MIP_INDEXED ? bytes && bytes<=512 && !(bytes&31):bytes==0;
}

static inline unsigned model_mip_levels(unsigned width)
{
    unsigned levels=0;
    while(width>1 && levels<7){width>>=1;levels++;}
    return levels;
}

static inline unsigned model_mip_chain_bytes(unsigned width,unsigned height,unsigned layout)
{
    unsigned format=(layout&~MODEL_MIP_INDEXED)>>4,levels=layout&15,bytes=0;
    if(width!=height || width<8 || width>512 || (width&(width-1)) ||
       format<MODEL_MIP_5551 || format>MODEL_MIP_4444 || levels!=model_mip_levels(width))return 0;
    for(unsigned l=0;l<=levels;l++)bytes+=model_mip_image_bytes(width>>l,layout);
    return bytes;
}

#endif
