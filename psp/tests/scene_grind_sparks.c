/* Run the authored opening scripts twice on the same Scene. The second
   Grind Square interval must resume the effect's independent motion phase. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "scene.h"
#include "scene_archive.h"
#include "source_data_scene_tables.h"

typedef struct { int first,last,first_frame; } Interval;
typedef struct { int id;Interval interval[2]; } Opening;

static unsigned zero_random(void *ctx){(void)ctx;return 0;}

static void check_opening(Scene *scene,const Opening *opening,FILE *archive,int character)
{
    uint32_t rec[5];
    assert(scene_archive_record(archive,opening->id,rec)==1);
    void *image=malloc(rec[4]);assert(image);
    assert(!fseek(archive,rec[3],SEEK_SET) && fread(image,1,rec[4],archive)==rec[4]);
    assert(scene_start(scene,image,rec[4],rec[2],opening->id,rec[1],character));
    scene->random15=zero_random;
    unsigned seen=0,expected=0;
    for(unsigned i=0;i<2;i++){
        const Interval *w=&opening->interval[i];if(w->first)expected+=w->last-w->first+1;
    }
    for(unsigned tick=0;tick<4000 && scene_busy(scene);tick++){
        if(scene->phase==0xf)scene_play(scene);
        scene_tick(scene);assert(!scene->error);
        int clock=(int)scene->clock,frame=-1;
        for(unsigned i=0;i<2;i++){
            const Interval *w=&opening->interval[i];
            if(w->first && clock>=w->first && clock<=w->last)
                frame=(clock-w->first+w->first_frame)%11;
        }
        assert((scene->player.active && scene->player_grind_sparks)==(frame>=0));
        if(frame>=0){assert(scene->player_spark_frame==frame);seen++;}
    }
    assert(scene->phase==0x14 && seen==expected);
    free(image);
}

int main(void)
{
    /* Clocks are the PSP VM clock after its child update. Direct Flycast
       dispatches matched the same pose/frame sequence throughout all three
       grinding stage openings, including transition references 100 and 102. */
    const Opening openings[]={
        {7,{{0}}},{32,{{0}}},{60,{{196,307,0}}},
        {74,{{98,278,0}}},{91,{{269,411,0}}},
        {97,{{199,266,0},{392,409,6}}},{102,{{0}}}
    };
    assert(!source_data_scene_tables_load());
    FILE *archive=fopen("scenes.bin","rb");assert(archive);
    Scene scene;
    for(int run=0;run<2;run++)for(int character=0;character<16;character++)
        for(unsigned id=0;id<sizeof openings/sizeof openings[0];id++)
            check_opening(&scene,openings+id,archive,character);
    fclose(archive);
}
