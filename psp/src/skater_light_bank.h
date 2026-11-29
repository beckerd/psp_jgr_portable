#ifndef JGR_SKATER_LIGHT_BANK_H
#define JGR_SKATER_LIGHT_BANK_H
#include <stdint.h>
#include <math.h>
/* SKL1 stores one index per source sector and one copy of each pair of lights.
   Final Groove uses constructor lights throughout its stage. */
enum { SKATER_SECTORS = 63+114+46+1+71+81, SKATER_LIGHT_LIMIT = 64 };
static const unsigned short skater_sector_base[]={0,63,177,223,224,295,376};
typedef struct {
    float normal[8]; /* RGB, world direction, diffuse, ambient */
    uint32_t colors[2][3];
    float direction[3];
} SkaterLightRow;
typedef struct {
    char magic[4];
    uint32_t count;
    uint8_t sector[SKATER_SECTORS];
} SkaterLightIndex;
static inline int skater_light_valid(const SkaterLightRow *r)
{
    for(unsigned i=0;i<8;i++)if(!isfinite(r->normal[i]))return 0;
    for(unsigned i=0;i<3;i++)
        if(r->normal[i]<0 || r->normal[i]>1 || !isfinite(r->direction[i]) ||
           r->colors[0][i]>255 || r->colors[1][i]>255)return 0;
    return 1;
}
#endif
