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
enum { GRIND_SOURCE_MIP_COUNT=15 };
typedef struct {
    uint32_t key,width,offset,bytes,checksum;
} GrindSourceRecord;
typedef struct {
    char magic[4];
    uint32_t count,bytes;
    GrindSourceRecord records[GRIND_SOURCE_MIP_COUNT];
} GrindSourceHeader;
typedef struct GrindSourcePage {
    unsigned char *pixels;
    unsigned char levels,clut_blocks,sharp;
} GrindSourcePage;
static inline uint32_t grind_mip_hash(uint32_t h,const unsigned char *p,unsigned n)
{
    for(unsigned i=0;i<n;i++)h=(h^p[i])*16777619u;
    return h;
}
static inline unsigned grind_source_lower_bytes(unsigned width)
{
    unsigned n=0;
    for(unsigned l=1;l<=model_mip_levels(width);l++)n+=model_mip_image_bytes(width>>l,MODEL_MIP_INDEXED);
    return n;
}
#ifndef GRIND_SOURCE_CONVERTER
static inline FILE *grind_source_open(GrindSourceHeader *h)
{
    FILE *f=fopen(GRIND_SOURCE_MIP_FILE,"rb");
    if(!f)return NULL;
    if(fread(h,1,sizeof *h,f)!=sizeof *h || memcmp(h->magic,"GSM1",4) || h->count!=GRIND_SOURCE_MIP_COUNT)goto bad;
    unsigned end=sizeof *h;
    for(unsigned i=0;i<h->count;i++){
        const GrindSourceRecord *r=h->records+i;
        if((r->width!=64 && r->width!=128 && r->width!=256) || r->offset!=end ||
           r->bytes!=grind_source_lower_bytes(r->width))goto bad;
        end+=r->bytes;
    }
    if(h->bytes!=end || fseek(f,0,SEEK_END) || ftell(f)!=(long)end)goto bad;
    return f;
bad:
    fclose(f);return NULL;
}
static inline int grind_source_read_key(FILE *f,const GrindSourceHeader *h,GrindSourcePage *out,
                                        unsigned width,uint32_t hash,const unsigned char *pixels)
{
    for(unsigned i=0;i<h->count;i++){
        const GrindSourceRecord *r=h->records+i;
        if(r->key!=hash || r->width!=width)continue;
        unsigned char *p=memalign(64,r->bytes);
        if(!p)return 0;
        if(fseek(f,r->offset,SEEK_SET) || fread(p,1,r->bytes,f)!=r->bytes ||
           grind_mip_hash(2166136261u,p,r->bytes)!=r->checksum){free(p);return 0;}
        unsigned maximum=0;
        for(unsigned j=0;j<width*width;j++)if(pixels[j]>maximum)maximum=pixels[j];
        for(unsigned j=0;j<r->bytes;j++)if(p[j]>maximum)maximum=p[j];
        /* The Killer model uses MipMap D=2 rather than the normal D=4. */
        *out=(GrindSourcePage){p,model_mip_levels(width),maximum/8+1,hash==0x136366aau};
#ifdef __PSP__
        sceKernelDcacheWritebackRange(p,r->bytes);
#endif
        return 1;
    }
    return 0;
}
static inline int grind_source_read(FILE *f,const GrindSourceHeader *h,GrindSourcePage *out,
                                    unsigned width,const unsigned char *palette,const unsigned char *pixels)
{
    uint32_t hash=grind_mip_hash(2166136261u,palette,1024);
    hash=grind_mip_hash(hash,pixels,width*width);
    return grind_source_read_key(f,h,out,width,hash,pixels);
}
#endif
#endif
