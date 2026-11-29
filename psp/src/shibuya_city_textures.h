#ifndef SHIBUYA_CITY_TEXTURES_H
#define SHIBUYA_CITY_TEXTURES_H

#include "stage_texture_pack.h"

/* JGM4 retains the ordinary JGM3 image directory. Its tail contains these
   four original area pages at the same 128px base size as the city bank.
   Other area bindings reuse an existing base-bank page. */
#define SHIBUYA_CITY_METADATA 0xcc6c6791u
#define SHIBUYA_JGM_BYTES (3u*1024u*1024u)
enum {SHIBUYA_EXTRA_PAGES=4, SHIBUYA_PAGE_WIDTH=128};
typedef struct {
    StageTextureLayout layout;
    unsigned bytes;
} ShibuyaCityPage;

enum { SHIBUYA_DEFAULT, SHIBUYA_HILL_STOREFRONT, SHIBUYA_HILL_WALL,
       SHIBUYA_HIGHWAY, SHIBUYA_TERMINAL_STOREFRONT, SHIBUYA_USE_CITY_158 };
static inline unsigned shibuya_page_override(unsigned area,unsigned texture)
{
    switch(texture){
    case 205: return area==1 ? SHIBUYA_HILL_STOREFRONT:area==3 ? SHIBUYA_TERMINAL_STOREFRONT:0;
    case 225: return area==1 ? SHIBUYA_USE_CITY_158:area==2 ? SHIBUYA_HIGHWAY:0;
    case 241: return area==1 || area==2 ? SHIBUYA_HILL_WALL:0;
    default: return 0;
    }
}
/* Shibuya's sector-change callback 05d8e8 swaps one resident area at each
   connecting passage. Use the sector's area on direct starts and relocations.
   The common entry and the connecting sectors retain the last area. */
static inline unsigned shibuya_texture_area(unsigned area,int previous,int sector)
{
    if(previous==58 && sector==57)return 3;
    if(previous==57 && sector==58)return 1;
    if(previous==53 && sector==52)return 2;
    if(previous==52 && sector==53)return 3;
    if(sector>=5 && sector<=21)return 1;
    if(sector>=22 && sector<=28)return 2;
    if(sector>=29 && sector<=50)return 3;
    return area ? area:1;
}
#endif
