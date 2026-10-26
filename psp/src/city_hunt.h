#ifndef JGR_CITY_HUNT_H
#define JGR_CITY_HUNT_H
#include <string.h>
#include <math.h>
/* Best-first search, not a claim that costs are additive. Both siblings are
   measured against adjacent baselines and retained. A material leaf expands
   into its admitted batches. A bounded search may end with unresolved groups. */
enum { HUNT_NONE=0,HUNT_MATERIAL=1,HUNT_BATCH=2 };
#define HUNT_TEXTURES 513u /* slot 512 represents an untextured material */
#define HUNT_BATCHES 8192u
#define HUNT_NODES 64u
#define HUNT_WINDOWS 96u
#define HUNT_SPLITS 14u
typedef struct {
    unsigned kind,material,low,high,count,cut,parent,expanded,tested,inherited;
    float saved_us,noise_us,work_saved_us;
} CityHuntNode;
typedef struct {float gpu_us,work_us,mad_us;unsigned valid;} CityHuntMeasure;
typedef struct {
    CityHuntNode nodes[HUNT_NODES];
    int window[HUNT_WINDOWS];
    unsigned nodes_used,windows_used,group_first,group_kind,splits,done,failed;
    int final_node;
    float verified_us[2],verified_noise_us[2];
} CityHuntPlan;
typedef unsigned (*CityHuntPartition)(unsigned kind,unsigned material,unsigned low,unsigned high,unsigned *cut);
static inline int city_hunt_matches(unsigned kind,unsigned material,unsigned low,unsigned high,
                                    unsigned batch,unsigned key)
{return kind==HUNT_MATERIAL ? key>=low && key<=high:
        kind==HUNT_BATCH && key==material && batch>=low && batch<=high;}
static inline int city_hunt_add(CityHuntPlan *p,CityHuntNode node)
{
    if(p->nodes_used==HUNT_NODES){p->failed=p->done=1;return -1;}
    unsigned i=p->nodes_used++;p->nodes[i]=node;return (int)i;
}
static inline void city_hunt_schedule(CityHuntPlan *p,unsigned kind,int a,int b)
{
    unsigned n=kind==0 ? 3:5;
    if(p->windows_used+n>HUNT_WINDOWS){p->failed=p->done=1;return;}
    p->group_first=p->windows_used;p->group_kind=kind;
    p->window[p->windows_used++]=-1;p->window[p->windows_used++]=a;
    p->window[p->windows_used++]=-1;
    if(n==5){p->window[p->windows_used++]=b;p->window[p->windows_used++]=-1;}
}
static inline void city_hunt_start(CityHuntPlan *p)
{
    memset(p,0,sizeof *p);p->final_node=-1;
    CityHuntNode root={.kind=HUNT_MATERIAL,.high=HUNT_TEXTURES*2-1,.parent=~0u};
    city_hunt_add(p,root);city_hunt_schedule(p,0,0,-1);
}
static inline void city_hunt_score(CityHuntNode *n,const CityHuntMeasure *a,
                                   const CityHuntMeasure *test,const CityHuntMeasure *b)
{
    n->saved_us=(a->gpu_us+b->gpu_us)*.5f-test->gpu_us;
    n->work_saved_us=(a->work_us+b->work_us)*.5f-test->work_us;
    /* This is a conservative search/noise gate, not a confidence interval. */
    n->noise_us=fmaxf(350.f,fabsf(a->gpu_us-b->gpu_us)+a->mad_us+b->mad_us+2.f*test->mad_us);
    n->tested=1;
}
static inline void city_hunt_group_complete(CityHuntPlan *p,const CityHuntMeasure *m,CityHuntPartition partition)
{
    unsigned first=p->group_first,n=p->group_kind ? 5:3;
    for(unsigned i=0;i<n;i++)if(!m[first+i].valid){p->failed=p->done=1;return;}
    for(unsigned offset=1;offset<n;offset+=2) {
        CityHuntNode *node=p->nodes+p->window[first+offset];
        CityHuntNode result=*node;
        city_hunt_score(&result,m+first+offset-1,m+first+offset,m+first+offset+1);
        if(p->group_kind==2) {
            p->verified_us[offset/2]=result.saved_us;p->verified_noise_us[offset/2]=result.noise_us;
        } else {
            *node=result;
            node->count=partition(node->kind,node->material,node->low,node->high,&node->cut);
        }
    }
    if(p->group_kind==2){p->done=1;return;}
    /* Material and all its admitted batches select the same geometry.
       Record the inherited score explicitly instead of inventing a trial. */
    unsigned count=p->nodes_used;
    for(unsigned i=0;i<count;i++) {
        CityHuntNode *a=p->nodes+i;
        if(!a->tested || a->expanded || a->kind!=HUNT_MATERIAL || a->count!=1 || a->saved_us<=a->noise_us)continue;
        unsigned key=a->cut;CityHuntNode child=*a;
        child.kind=HUNT_BATCH;child.material=key;child.low=0;child.high=HUNT_BATCHES-1;
        child.parent=i;child.inherited=1;
        child.count=partition(child.kind,child.material,child.low,child.high,&child.cut);
        if(!child.count)continue;
        if(city_hunt_add(p,child)<0)return;
        a->expanded=1;
    }
    int best=-1,frontier=-1;
    for(unsigned i=0;i<p->nodes_used;i++) {
        const CityHuntNode *a=p->nodes+i;
        if(!a->tested || a->expanded || !a->count || a->saved_us<=a->noise_us)continue;
        if(frontier<0 || a->saved_us>p->nodes[frontier].saved_us)frontier=(int)i;
        if(a->count>1 && (best<0 || a->saved_us>p->nodes[best].saved_us))best=(int)i;
    }
    if(best<0 || p->splits==HUNT_SPLITS) {
        if(frontier<0){p->done=1;return;}
        p->final_node=frontier;city_hunt_schedule(p,2,frontier,frontier);return;
    }
    CityHuntNode *parent=p->nodes+best;
    CityHuntNode a={.kind=parent->kind,.material=parent->material,.low=parent->low,.high=parent->cut,.parent=(unsigned)best};
    CityHuntNode b=a;b.low=parent->cut+1;b.high=parent->high;
    int left=city_hunt_add(p,a),right=city_hunt_add(p,b);
    if(left<0 || right<0)return;
    parent->expanded=1;p->splits++;city_hunt_schedule(p,1,left,right);
}
#endif
