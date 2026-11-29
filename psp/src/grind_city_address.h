#ifndef JGR_GRIND_CITY_ADDRESS_H
#define JGR_GRIND_CITY_ADDRESS_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* One record per original material group, in the published JGS batch order.
   Combined groups retain every observed mode rather than guessing one. */
#define GRIND_CITY_ADDRESS_FILE "grind-city-address.bin"
#define GRIND_CITY_ADDRESS_KEY UINT32_C(0xbcc41b89)
enum { GRIND_CITY_ADDRESS_BATCHES=1795, GRIND_CITY_CLAMP_RUN=0x40 };
typedef struct {
    uint16_t source_wraps;
    uint8_t uv_divisors,equivalent_mode; /* 0x80 | equivalent mode, or 0x40 | leading clamp-U triangle count. */
} GrindCityBatchAddress;
typedef struct {
    char magic[4];
    uint32_t geometry_key,batches,checksum;
    GrindCityBatchAddress rows[GRIND_CITY_ADDRESS_BATCHES];
} GrindCityAddress;
static inline uint32_t grind_city_address_checksum(const GrindCityAddress *cache)
{
    const unsigned char *p=(const unsigned char *)cache->rows;
    uint32_t h=2166136261u;
    for(unsigned i=0;i<sizeof cache->rows;i++)h=(h^p[i])*16777619u;
    return h;
}
static inline int grind_city_address_read(GrindCityAddress *cache,const char *path,
                                          uint32_t geometry_key,unsigned batches)
{
    if(geometry_key!=GRIND_CITY_ADDRESS_KEY || batches!=GRIND_CITY_ADDRESS_BATCHES)return 0;
    FILE *file=fopen(path,"rb");
    if(!file)return 0;
    int ok=fread(cache,1,sizeof *cache,file)==sizeof *cache && fgetc(file)==EOF && !ferror(file);
    fclose(file);
    return ok && !memcmp(cache->magic,"SCW1",4) && cache->geometry_key==geometry_key &&
           cache->batches==batches && grind_city_address_checksum(cache)==cache->checksum;
}
#endif
