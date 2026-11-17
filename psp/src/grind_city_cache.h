#ifndef JGR_GRIND_CITY_CACHE_H
#define JGR_GRIND_CITY_CACHE_H
#include "portable_asset_identity.h"
/* Optional desktop-prepared package. Four fixed header reads at level load;
   no conversion, directory walk, geometry processing or frame-time work.
   The desktop installer publishes ready.bin only after all four files. */
static const char *grind_city_path(char *path,unsigned capacity,int stage,const char *ext,int prepared)
{
    if(prepared)snprintf(path,capacity,"data/cache/grind_city/stage6.%s",ext);
    else snprintf(path,capacity,"stage%d.%s",stage,ext);
    return path;
}
static int grind_city_cache_ready(void)
{
    unsigned seal[8],headers[4][8];
    FILE *f=fopen("data/cache/grind_city/ready.bin","rb");if(!f)return 0;
    int valid=fread(seal,1,sizeof seal,f)==sizeof seal && fgetc(f)==EOF;fclose(f);
    if(!valid || seal[0]!=0x31434647u || seal[1]!=1 || seal[2]!=JGR_ASSET_MANIFEST_CRC32)return 0;
    static const char *ext[4]={"jgs","jrs","jvo","jgm"};
    static const unsigned magic[4]={0x3153474au,0x3153524au,0x354f564au,0x334d474au};
    for(unsigned i=0;i<4;i++) {
        char path[96];f=fopen(grind_city_path(path,sizeof path,6,ext[i],1),"rb");if(!f)return 0;
        valid=fread(headers[i],1,32,f)==32 && headers[i][0]==magic[i] &&
            !fseek(f,0,SEEK_END) && ftell(f)==(long)seal[3+i];fclose(f);if(!valid)return 0;
    }
    /* The ordinary loaders validate geometry, visibility and mip bindings. */
    return headers[1][1]==6 && headers[1][7]==headers[3][1] &&
        headers[0][1]==headers[3][2] && headers[0][2]==headers[1][5] &&
        headers[0][3]==headers[1][6] && headers[2][1]==headers[0][2] && headers[2][3]==seal[7];
}
#endif
