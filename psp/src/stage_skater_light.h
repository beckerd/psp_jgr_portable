#ifndef JGR_STAGE_SKATER_LIGHT_H
#define JGR_STAGE_SKATER_LIGHT_H
#include "charanim.h"
#include "skater_light_bank.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The first stage load reads the bank. Every later sector lookup uses the
   resident index. */
static inline const SkaterLightRow *stage_skater_light_row(unsigned stage,int sector)
{
    static SkaterLightIndex index;
    static SkaterLightRow *rows;
    if(stage<1 || stage>6)return NULL;
    if(!rows){
        FILE *f=fopen("skaterlights.bin","rb");
        if(!f)return 0;
        SkaterLightRow *pending=NULL;
        if(fread(&index,sizeof index,1,f)==1 && !memcmp(index.magic,"SKL1",4) &&
           index.count && index.count<=SKATER_LIGHT_LIMIT){
            pending=malloc(index.count*sizeof *rows);
            if(pending && fread(pending,sizeof *rows,index.count,f)==index.count && fgetc(f)==EOF){
                unsigned i=0;
                while(i<index.count && skater_light_valid(pending+i))i++;
                unsigned s=0;
                while(s<SKATER_SECTORS && index.sector[s]<index.count)s++;
                if(i==index.count && s==SKATER_SECTORS){rows=pending;pending=NULL;}
            }
        }
        free(pending);fclose(f);
        if(!rows)return NULL;
    }
    unsigned first=skater_sector_base[stage-1],end=skater_sector_base[stage];
    if(sector<0 || (unsigned)sector>=end-first)sector=0;
    return rows+index.sector[first+(unsigned)sector];
}
/* One sector's lights as numbers: normal RGB 0-2, direction 3-5, diffuse 6,
   ambient 7; cel colours 8-10 and 11-13, cel direction 14-16. */
enum { STAGE_LIGHT_VALUES=17, STAGE_LIGHT_FADE_TICKS=10 };
static inline void stage_light_values(const SkaterLightRow *r,float v[STAGE_LIGHT_VALUES])
{
    memcpy(v,r->normal,8*sizeof *v);
    for(unsigned k=0;k<3;k++){v[8+k]=(float)r->colors[0][k];v[11+k]=(float)r->colors[1][k];v[14+k]=r->direction[k];}
}
/* Both outputs are copied so scoped draws can retain them. */
static inline void stage_light_unpack(const float v[STAGE_LIGHT_VALUES],CharLight *normal,CharLight *cel)
{
    memset(normal,0,sizeof *normal);memset(cel,0,sizeof *cel);
    memcpy(normal->direction,v+3,sizeof normal->direction);
    normal->diffuse=v[6];normal->ambient=v[7];
    memcpy(cel->direction,v+14,sizeof cel->direction);cel->diffuse=1.f;
    for(unsigned k=0;k<3;k++){
        unsigned shift=16-8*k;
        normal->color[0]|=(unsigned)(v[k]*255.f)<<shift;
        /* PLAY selects slot 1 on positive intensity (293e64 / 2945ce). */
        cel->color[1]|=(unsigned)v[8+k]<<shift;
        cel->color[0]|=(unsigned)v[11+k]<<shift;
    }
}
static inline int stage_skater_lights(unsigned stage,int sector,CharLight *normal,CharLight *cel)
{
    const SkaterLightRow *r=normal && cel ? stage_skater_light_row(stage,sector):NULL;
    if(!r)return 0;
    float v[STAGE_LIGHT_VALUES];stage_light_values(r,v);stage_light_unpack(v,normal,cel);
    return 1;
}
/* 0c3a44 / 0c3d78 / 0c3dfc: Kogane's sector callback (03a368) fades the
   normal and the cel light to the new sector's row over ten game ticks,
   restarting from the values in effect; the stage start installs its
   sector's row at once (0c39e0). */
typedef struct {
    float now[STAGE_LIGHT_VALUES],step[STAGE_LIGHT_VALUES],target[STAGE_LIGHT_VALUES];
    unsigned ticks;int sector; /* -1: the next row is installed at once */
} StageLightFade;
static inline int stage_light_fade_sector(StageLightFade *f,unsigned stage,int sector,int fade)
{
    const SkaterLightRow *r=stage_skater_light_row(stage,sector);
    if(!r)return 0;
    stage_light_values(r,f->target);
    if(!fade || f->sector<0){memcpy(f->now,f->target,sizeof f->now);f->ticks=0;}
    else {
        for(unsigned i=0;i<STAGE_LIGHT_VALUES;i++)f->step[i]=(f->target[i]-f->now[i])/STAGE_LIGHT_FADE_TICKS;
        f->ticks=STAGE_LIGHT_FADE_TICKS;
    }
    f->sector=sector;return 1;
}
/* One game tick of the fade; 1 when the light changed. */
static inline int stage_light_fade_tick(StageLightFade *f)
{
    if(!f->ticks)return 0;
    if(--f->ticks)for(unsigned i=0;i<STAGE_LIGHT_VALUES;i++)f->now[i]+=f->step[i];
    else memcpy(f->now,f->target,sizeof f->now);
    return 1;
}
/* The normal light most of the stage's sectors share, which setup bakes
   into the city (portable_stage.c, fixed_city_light); NULL without one. */
static inline const float *stage_light_common(unsigned stage)
{
    const SkaterLightRow *first=stage_skater_light_row(stage,0);
    if(!first)return NULL;
    unsigned count=skater_sector_base[stage]-skater_sector_base[stage-1],balance=1;
    const float *common=first->normal;
    for(unsigned i=1;i<count;i++){
        const float *next=stage_skater_light_row(stage,(int)i)->normal;
        if(!balance){common=next;balance=1;}
        else if(!memcmp(common,next,sizeof first->normal))balance++;
        else balance--;
    }
    unsigned matches=0;
    for(unsigned i=0;i<count;i++){
        const float *next=stage_skater_light_row(stage,(int)i)->normal;
        if(!memcmp(common,next,sizeof first->normal))matches++;
    }
    return matches*2>count ? common:NULL;
}
/* The city holds base x common light. The GE makes scale x colour + lift of
   it, which is base x current light on the lit faces: RGB, diffuse and
   ambient may differ, the direction stays. GE colours, red lowest. */
static inline void stage_light_city_terms(const float now[8],const float common[8],unsigned *scale,unsigned *lift)
{
    *scale=0xffffffu;*lift=0;
    if(!(common[6]>0.f))return;
    float k=now[6]/common[6];unsigned s=0,l=0;
    for(unsigned c=0;c<3;c++){
        if(!(common[c]>0.f))return;
        float a=now[c]/common[c]*k,b=now[c]*(now[7]-k*common[7]);
        a=a<0.f ? 0.f:a>1.f ? 1.f:a;b=b<0.f ? 0.f:b>1.f ? 1.f:b;
        s|=(unsigned)(a*255.f+.5f)<<(8*c);l|=(unsigned)(b*255.f+.5f)<<(8*c);
    }
    *scale=s;*lift=l;
}
#endif
