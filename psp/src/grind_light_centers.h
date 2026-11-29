#ifndef JGR_GRIND_LIGHT_CENTERS_H
#define JGR_GRIND_LIGHT_CENTERS_H
#include <stdint.h>
#define GRIND_LIGHT_CENTER_COUNT 47
#define GRIND_LIGHT_GEOMETRY_ID UINT32_C(0x4894d2f2)
#define GRIND_LIGHT_CENTER_FILE "grind_light_centers.bin"
typedef struct {
    char magic[4];
    uint32_t geometry_id,count,checksum;
    float centers[GRIND_LIGHT_CENTER_COUNT][3];
} GrindLightCenters;

static inline uint32_t grind_light_centers_checksum(const GrindLightCenters *v)
{
    uint32_t h=UINT32_C(2166136261);
    const unsigned char *p=(const unsigned char *)v->centers;
    for(unsigned i=0;i<sizeof v->centers;i++)h=(h^p[i])*UINT32_C(16777619);
    return h;
}
#endif
