/* Stage 3 mission 1. Compare the gameplay grid against every original
   supplemental grid entry, then run the regular player through the site. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "city_collision.h"
#include "set_collision.h"
#include "player.h"

const char *TRICK_NAMES[7][30];
unsigned char TRICK_GRIND_IDS[16][2][6],TRICK_AIR_IDS[16][2][4];
int TRICK_POINTS[20],TRICK_BONUS[16];
void load_player_tables(void);

static const int original_boxes[]={47587,47647,47695,47947,47959};
static void compare_grids(const Collision *before,const Collision *after)
{
    assert(before->nbase==after->nbase && before->ntri==after->ntri);
    assert(before->gw==after->gw && before->gh==after->gh);
    unsigned seen[5]={0};
    for(int cell=0;cell<before->gw*before->gh;cell++) {
        int kept=after->cellstart[cell];
        for(int j=before->cellstart[cell];j<before->cellstart[cell+1];j++) {
            int id=col_grid_index(before,j),box=0;
            while(box<5 && (unsigned)(id-original_boxes[box])>=12)box++;
            if(box<5)seen[box]|=1u<<(id-original_boxes[box]);
            else {
                assert(kept<after->cellstart[cell+1]);
                assert(col_grid_index(after,kept++)==id);
            }
        }
        assert(kept==after->cellstart[cell+1]);
    }
    for(int i=0;i<5;i++)assert(seen[i]==0xfff);
}

static void place_mission(Collision *city)
{
    FILE *bank=fopen("stage3.sob","rb"),*set=fopen("set20_obj.bin","rb");
    unsigned header[3],counts[13];
    ColTri shapes[13][49];
    assert(bank && set && fread(header,4,2,bank)==2 && header[1]==13);
    for(int i=0;i<13;i++) {
        assert(fread(counts+i,4,1,bank)==1 && counts[i]<=49);
        assert(fread(shapes[i],sizeof(ColTri),counts[i],bank)==counts[i]);
    }
    assert(fread(header,4,3,set)==3 && header[1]==1 && header[2]==15);
    int trucks=0;
    for(unsigned i=0;i<header[2];i++) {
        unsigned placement[2];float transform[4];
        assert(fread(placement,4,2,set)==2 && fread(transform,4,4,set)==4);
        unsigned type=placement[1];assert(type<13);
        assert(!set_collision_append(city,shapes[type],counts[type],
            transform[0],transform[1],transform[2],transform[3]));
        trucks+=type==9;
    }
    assert(trucks==1 && fgetc(set)==EOF && fgetc(bank)==EOF);
    fclose(set);fclose(bank);
}

static int approach(const Collision *city,int heading,float *peak)
{
    float angle=heading*(3.14159265358979323846f/16.f);
    Player skater;
    player_init(&skater,1462.75f-35.f*sinf(angle),-69.88f,-893.25f-35.f*cosf(angle));
    skater.yaw=angle;skater.speed=4.f;skater.world_stage=3;skater.trick_hud.blocked=1;
    int sideways=0;
    *peak=skater.y;
    for(int i=0;i<35;i++) {
        player_update_axes(&skater,city,0,-1,0,0,angle,1.f/30.f);
        if(skater.onground && skater.surf==32 && abs(skater.pitch)==16384)sideways=1;
        if(skater.y>*peak)*peak=skater.y;
    }
    return sideways;
}

static void check_street_and_truck(const Collision *before,const Collision *after)
{
    /* A camera ray through the offending street face, and vertical
       contacts on the real truck bed (17) and its grind rail (3). */
    const float start[]={1460.925f,-60.513f,-885.169f};
    const float end[]={1462.569f,-60.513f,-888.815f};
    ColHit hit;
    assert(col_probe(before,start,end,0,&hit) && hit.tri==47699);
    assert(!col_probe_any(after,start,end,0));
    ColRenderOcclusionStats stats;
    assert(col_render_occlusion(before,start,end,&stats)==COL_RENDER_BLOCKED);
    assert(col_render_occlusion(after,start,end,&stats)==COL_RENDER_CLEAR);
    for(int rail=0;rail<=1;rail++) {
        float x=rail?1422.9613f:1432.7728f,z=rail?-826.6624f:-820.2887f;
        float top[]={x,-32.f,z},bottom[]={x,-72.f,z};
        unsigned mask=rail?4:1;
        ColHit original;
        assert(col_probe(before,top,bottom,mask,&original) && original.tri>=before->nbase);
        assert(col_probe(after,top,bottom,mask,&hit) && hit.tri==original.tri);
        assert(hit.surf==(rail?3:17) && hit.p[1]==original.p[1]);
    }
}

int main(void)
{
    load_player_tables();
    Collision before={0},after={0};
    assert(!col_load(&before,"stage3.col") && !city_collision_load(&after,"stage3.col",3));
    compare_grids(&before,&after);
    for(int attempt=0;attempt<2;attempt++) {
        place_mission(&before);place_mission(&after);
        assert(!col_rebuild(&before) && !city_collision_rebuild(&after,3));
        compare_grids(&before,&after);
        check_street_and_truck(&before,&after);
        int affected=0;
        for(int heading=0;heading<32;heading++) {
            float old_peak,peak;
            affected+=approach(&before,heading,&old_peak);
            assert(!approach(&after,heading,&peak));
            if(heading==16)assert(old_peak-peak>49.f && peak< -68.f);
        }
        assert(affected>=20);
        col_reset_extra(&before);city_collision_reset(&after,3);
        compare_grids(&before,&after);
    }
    col_free(&before);col_free(&after);
    puts("Benten actor boxes, street approaches, mission placements and retry passed");
    return 0;
}
