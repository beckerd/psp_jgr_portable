#ifndef JGR_VEHICLE_SHADOW_H
#define JGR_VEHICLE_SHADOW_H
#include <math.h>
#include <string.h>
#define VEHICLE_SHADOW_LIFT .25f
typedef struct {const char *name;unsigned key,count;} VehicleShadowBank;
static const VehicleShadowBank *vehicle_shadow_bank(const char *path,const void *metadata,unsigned bytes,
                                                    const VehicleShadowBank *banks,unsigned count)
{
    const char *name=strrchr(path,'/');name=name ? name+1:path;
    for(unsigned i=0;i<count;i++)if(!strcmp(name,banks[i].name)) {
        unsigned hash=2166136261u;const unsigned char *p=metadata;
        for(unsigned j=0;j<bytes;j++)hash=(hash^p[j])*16777619u;
        return hash==banks[i].key ? banks+i:NULL;
    }
    return NULL;
}
/* Only complete small, flat, black shadow batches qualify. Return original
   (1), already lifted (2), or not a matching plane (0). Materials are intact. */
static int vehicle_shadow_plane(const unsigned char *v,unsigned stride,unsigned count,float lift)
{
    if((count!=4 && count!=6) || !isfinite(lift) || lift<=0.f)return 0;
    float first;memcpy(&first,v+16,4);int state=first>=.009f && first<=.012f ? 1:2;
    float base=first-(state==2 ? lift:0.f);
    if(!isfinite(base) || base<.009f || base>.012f)return 0;
    for(unsigned j=0;j<count;j++,v+=stride) {
        unsigned color;float p[3];memcpy(&color,v+8,4);memcpy(p,v+12,12);
        if(color!=0x65000000u || !isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2]) ||
           fabsf(p[1]-first)>.00001f)return 0;
    }
    return state;
}
static void vehicle_shadow_move(unsigned char *v,unsigned stride,unsigned count,float lift)
{
    for(unsigned j=0;j<count;j++,v+=stride){float y;memcpy(&y,v+16,4);y+=lift;memcpy(v+16,&y,4);}
}
#endif
