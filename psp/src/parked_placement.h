#ifndef JGR_PARKED_PLACEMENT_H
#define JGR_PARKED_PLACEMENT_H

#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t enabled;uint16_t intact[18]; } ParkedStageRules;
typedef struct { uint8_t bank,subset;uint16_t index;int32_t pitch,roll; } ParkedPlacementAngles;
typedef struct {
    char magic[4];
    float tuning[5];
    ParkedStageRules stages[6];
    uint32_t count;
    ParkedPlacementAngles angles[];
} ParkedRules;
_Static_assert(sizeof(ParkedRules)==268 && sizeof(ParkedPlacementAngles)==12,"PMO1 record layout");

static inline int parked_rules_valid(const ParkedRules *rules,int bytes)
{
    if(!rules || bytes<(int)sizeof *rules || memcmp(rules->magic,"PMO1",4))return 0;
    unsigned payload=(unsigned)bytes-sizeof *rules;
    if(payload%sizeof *rules->angles || rules->count!=payload/sizeof *rules->angles)return 0;
    for(int i=0;i<5;i++)if(!isfinite(rules->tuning[i]) || rules->tuning[i]<=0.f)return 0;
    return 1;
}
static inline unsigned parked_angle_key(unsigned bank,unsigned subset,unsigned index)
{return (bank<<24)|(subset<<16)|index;}
static inline const ParkedPlacementAngles *parked_angles_find(const ParkedRules *rules,unsigned bank,unsigned subset,unsigned index)
{
    unsigned key=parked_angle_key(bank,subset,index),lo=0,hi=rules->count;
    while(lo<hi) {
        unsigned mid=lo+(hi-lo)/2;const ParkedPlacementAngles *a=rules->angles+mid;
        unsigned current=parked_angle_key(a->bank,a->subset,a->index);
        if(current==key)return a;
        if(current<key)lo=mid+1;else hi=mid;
    }
    return NULL;
}
#endif
