#ifndef JGR_STAGE_SKATER_LIGHT_H
#define JGR_STAGE_SKATER_LIGHT_H
#include "charanim.h"
#include "skater_light_bank.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The first stage load reads the bank. Every later sector lookup uses the
   resident index. Both outputs are copied so scoped draws can retain them. */
static inline int stage_skater_lights(unsigned stage,int sector,CharLight *normal,CharLight *cel)
{
    static SkaterLightIndex index;
    static SkaterLightRow *rows;
    if(stage<1 || stage>6 || !normal || !cel)return 0;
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
        if(!rows)return 0;
    }
    unsigned first=skater_sector_base[stage-1],end=skater_sector_base[stage];
    if(sector<0 || (unsigned)sector>=end-first)sector=0;
    const SkaterLightRow *r=rows+index.sector[first+(unsigned)sector];
    memset(normal,0,sizeof *normal);memset(cel,0,sizeof *cel);
    memcpy(normal->direction,r->normal+3,sizeof normal->direction);
    normal->diffuse=r->normal[6];normal->ambient=r->normal[7];
    memcpy(cel->direction,r->direction,sizeof cel->direction);cel->diffuse=1.f;
    for(unsigned k=0;k<3;k++){
        unsigned shift=16-8*k;
        normal->color[0]|=(unsigned)(r->normal[k]*255.f)<<shift;
        /* PLAY selects slot 1 on positive intensity (293e64 / 2945ce). */
        cel->color[1]|=r->colors[0][k]<<shift;
        cel->color[0]|=r->colors[1][k]<<shift;
    }
    return 1;
}
#endif
