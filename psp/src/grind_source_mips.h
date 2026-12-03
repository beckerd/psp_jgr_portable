#ifndef JGR_GRIND_SOURCE_MIPS_H
#define JGR_GRIND_SOURCE_MIPS_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "model_texture_mips.h"

/* Optional lower levels indexed into the immutable installed PSP palette.
   The key covers both the full original palette and the base image. */
#define GRIND_SOURCE_MIP_FILE "data/cache/grind-source-mips.bin"
#define LOVE_SOURCE_MIP_FILE "love_prop_mips.bin"
enum { GRIND_SOURCE_MIP_COUNT=10, LOVE_SOURCE_MIP_COUNT=55 };
typedef struct {
    uint32_t key,width,offset,bytes,checksum;
} GrindSourceRecord;
typedef struct GrindSourcePage {
    unsigned char *pixels;
    unsigned char levels,clut_blocks,sharp;
} GrindSourcePage;
static inline uint32_t grind_mip_hash(uint32_t h,const unsigned char *p,unsigned n)
{
    for(unsigned i=0;i<n;i++)h=(h^p[i])*16777619u;
    return h;
}
static inline unsigned source_mip_levels(unsigned width,int love)
{
    /* The 256px Love Attack atlases retain the ninth image for a far draw
       starting at 128px. A single GE texture can expose eight at a time. */
    return model_mip_levels(width)+(love && width==256);
}
static inline unsigned source_mip_bytes(unsigned width,unsigned levels)
{
    unsigned n=0;
    for(unsigned l=1;l<=levels;l++)n+=model_mip_image_bytes(width>>l,MODEL_MIP_INDEXED);
    return n;
}
#ifndef GRIND_SOURCE_CONVERTER
static inline FILE *source_mip_open(const char *path,const char magic[4],
                                    GrindSourceRecord *records,unsigned count)
{
    FILE *f=fopen(path,"rb");
    if(!f)return NULL;
    struct {char magic[4];uint32_t count,bytes;} header;
    if(fread(&header,1,sizeof header,f)!=sizeof header || memcmp(header.magic,magic,4) ||
       header.count!=count || fread(records,sizeof *records,count,f)!=count)goto bad;
    unsigned end=sizeof header+count*sizeof *records;
    for(unsigned i=0;i<count;i++){
        const GrindSourceRecord *r=records+i;
        if((r->width!=64 && r->width!=128 && r->width!=256) || r->offset!=end ||
           r->bytes!=source_mip_bytes(r->width,source_mip_levels(r->width,count==LOVE_SOURCE_MIP_COUNT)))goto bad;
        end+=r->bytes;
    }
    if(header.bytes!=end || fseek(f,0,SEEK_END) || ftell(f)!=(long)end)goto bad;
    return f;
bad:
    fclose(f);return NULL;
}
static inline int source_mip_read_key(FILE *f,const GrindSourceRecord *records,unsigned count,GrindSourcePage *out,
                                        unsigned width,uint32_t hash,const unsigned char *pixels)
{
    for(unsigned i=0;i<count;i++){
        const GrindSourceRecord *r=records+i;
        if(r->key!=hash || r->width!=width)continue;
        unsigned char *p=memalign(64,r->bytes);
        if(!p)return 0;
        if(fseek(f,r->offset,SEEK_SET) || fread(p,1,r->bytes,f)!=r->bytes ||
           grind_mip_hash(2166136261u,p,r->bytes)!=r->checksum){free(p);return 0;}
        unsigned maximum=0;
        for(unsigned j=0;j<width*width;j++)if(pixels[j]>maximum)maximum=pixels[j];
        for(unsigned j=0;j<r->bytes;j++)if(p[j]>maximum)maximum=p[j];
        /* The Killer model uses MipMap D=2 rather than the normal D=4. */
        *out=(GrindSourcePage){p,source_mip_levels(width,count==LOVE_SOURCE_MIP_COUNT),maximum/8+1,hash==0x136366aau};
#ifdef __PSP__
        sceKernelDcacheWritebackRange(p,r->bytes);
#endif
        return 1;
    }
    return 0;
}
#endif
#endif
