#include <assert.h>
#include <stdio.h>
#include "city_hunt.h"
static unsigned partition(unsigned kind,unsigned material,unsigned low,unsigned high,unsigned *cut)
{
    unsigned keys[128],n=0;
    for(unsigned i=0;i<128;i++)if(city_hunt_matches(kind,material,low,high,i,i/4)) {
        unsigned key=kind==HUNT_MATERIAL ? i/4:i;
        if(!n || keys[n-1]!=key)keys[n++]=key;
    }
    if(n)*cut=keys[n==1 ? 0:n/2-1];return n;
}
static float cost(const CityHuntNode *n)
{
    float total=0;
    for(unsigned i=0;i<128;i++)if(city_hunt_matches(n->kind,n->material,n->low,n->high,i,i/4))
        total+=i==18 ? 6000:i==88 ? 2000:0;
    return total;
}
int main(void)
{
    CityHuntPlan p;CityHuntMeasure m[HUNT_WINDOWS]={0};city_hunt_start(&p);
    unsigned at=0;
    while(!p.done) {
        for(;at<p.windows_used;at++) {
            int id=p.window[at];float saving=id<0 ? 0:cost(p.nodes+id);
            m[at]=(CityHuntMeasure){.gpu_us=40000-saving,.work_us=41000-saving,.mad_us=10,.valid=1};
        }
        city_hunt_group_complete(&p,m,partition);
        assert(p.nodes_used<=HUNT_NODES && p.windows_used<=3+HUNT_SPLITS*5+5);
    }
    assert(!p.failed && p.final_node>=0);
    const CityHuntNode *winner=p.nodes+p.final_node;
    assert(winner->kind==HUNT_BATCH && winner->count==1 && winner->cut==18);
    assert(p.verified_us[0]==6000 && p.verified_us[1]==6000);
    int second=0;
    for(unsigned i=0;i<p.nodes_used;i++)if(p.nodes[i].kind==HUNT_BATCH && p.nodes[i].count==1 && p.nodes[i].cut==88)second=1;
    assert(second); /* costly siblings remain searchable */
    city_hunt_start(&p);
    for(unsigned i=0;i<3;i++)m[i]=(CityHuntMeasure){.gpu_us=40000,.work_us=41000,.mad_us=10,.valid=1};
    city_hunt_group_complete(&p,m,partition);assert(p.done && !p.failed && p.final_node==-1);
    city_hunt_start(&p);m[1].valid=0;city_hunt_group_complete(&p,m,partition);assert(p.done && p.failed);
    city_hunt_start(&p);p.nodes_used=HUNT_NODES;
    assert(city_hunt_add(&p,(CityHuntNode){0})==-1 && p.failed);
    assert(!city_hunt_matches(HUNT_NONE,0,0,1025,0,0));
    assert(city_hunt_matches(HUNT_MATERIAL,0,513,1025,18,518));
    assert(!city_hunt_matches(HUNT_BATCH,5,0,8191,18,518));
    puts("city search checks passed: sibling retention, material/batch leaves, repeat verification, noise and bounds");
}
