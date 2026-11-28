#ifndef JGR_GRIND_CITY_CACHE_H
#define JGR_GRIND_CITY_CACHE_H
#include "portable_asset_identity.h"
#include "portable_crc32.h"
/* The desktop installer publishes ready.bin after validating all four files. */
static const char *grind_city_path(char *path,unsigned capacity,int stage,const char *ext,int prepared)
{
    if(prepared)snprintf(path,capacity,"data/cache/grind_city/stage6.%s",ext);
    else snprintf(path,capacity,"stage%d.%s",stage,ext);
    return path;
}

static int grind_city_contents(FILE *file,unsigned expected_crc)
{
    unsigned char buffer[4096];
    uint32_t crc=0xffffffffu;
    size_t count;
    if(fseek(file,0,SEEK_SET))return 0;
    while((count=fread(buffer,1,sizeof buffer,file))>0)
        crc=jgr_crc32_add(crc,buffer,count);
    return !ferror(file) && ~crc==expected_crc;
}

static int grind_city_cache_ready(void)
{
    unsigned seal[8],checksums[4],headers[4][8];
    FILE *f=fopen("data/cache/grind_city/ready.bin","rb");if(!f)return 0;
    int valid=fread(seal,1,sizeof seal,f)==sizeof seal;
    if(valid && seal[1]==2)valid=fread(checksums,1,sizeof checksums,f)==sizeof checksums;
    valid=valid && fgetc(f)==EOF;fclose(f);
    if(!valid || seal[0]!=0x31434647u)return 0;
    /* Old receipts covered the entire game. These releases shipped the exact
       same city produced by the current four input banks. */
    int legacy=seal[1]==1 && seal[2]!=JGR_ASSET_MANIFEST_CRC32;
    if(legacy) {
        if(JGR_GRIND_CITY_INPUT_CRC32!=0x5779222cu || seal[7]!=0xa761fbbbu ||
           (seal[2]!=0x1c5625d0u && seal[2]!=0xe27da7d5u &&
            seal[2]!=0x8c38f0aau && seal[2]!=0x0e554c68u))return 0;
    } else if(seal[1]!=1 && !(seal[1]==2 && seal[2]!=0 &&
                                seal[2]==JGR_GRIND_CITY_INPUT_CRC32))return 0;
    static const char *ext[4]={"jgs","jrs","jvo","jgm"};
    static const unsigned magic[4]={0x3153474au,0x3153524au,0x354f564au,0x334d474au};
    static const unsigned legacy_size[4]={2640144,5392,94414,704912};
    static const unsigned legacy_crc[4]={0x8d591d0eu,0x0933899bu,0x22cc473du,0x35abefd3u};
    for(unsigned i=0;i<4;i++) {
        if(seal[3+i]<32 || seal[3+i]>0x7fffffffu || (legacy && seal[3+i]!=legacy_size[i]))return 0;
        char path[96];f=fopen(grind_city_path(path,sizeof path,6,ext[i],1),"rb");if(!f)return 0;
        valid=fread(headers[i],1,32,f)==32 && headers[i][0]==magic[i] &&
            !fseek(f,0,SEEK_END) && ftell(f)==(long)seal[3+i] &&
            ((!legacy && seal[1]!=2) || grind_city_contents(f,legacy ? legacy_crc[i]:checksums[i]));
        fclose(f);if(!valid)return 0;
    }
    /* The ordinary loaders validate geometry, visibility and mip bindings. */
    return headers[1][1]==6 && headers[1][7]==headers[3][1] &&
        headers[0][1]==headers[3][2] && headers[0][2]==headers[1][5] &&
        headers[0][3]==headers[1][6] && headers[2][1]==headers[0][2] && headers[2][3]==seal[7];
}
#endif
