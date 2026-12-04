/* Synthetic geometry/parameters only. Exercise the production navigation. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/gang.h"
#define P_ACC 6
#define P_DEC 7
#define P_MAXTURN 21
int (*gang_wall)(void *,const float *,const float *);
static void *g_wall_ctx;
/* Host angle adapter; private integration also exercises the SH-4 table. */
static float heli_sin(int a){return sinf((a&65535)*0.000095873799242853f);}
static float heli_cos(int a){return heli_sin(a+16384);}
static int heli_turn(int a,int b,int cap){int d=(int16_t)(b-a);return d>cap?a+cap:d < -cap?a-cap:b;}
static void heli_vector_angles(const float *v,int *a)
{if(fabsf(v[0])>=.1f || fabsf(v[2])>=.1f)a[1]=(int)lrintf(atan2f(v[0],v[2])*10430.378350470453f);}
#include "../src/gang_navigation.inc"
static const float parameters[24]={[3]=2,[4]=3,[6]=.25f,[7]=.5f,[9]=6,[10]=8,[11]=8,[12]=2,[13]=3,[16]=1000,[21]=8192};
static GNode nodes[3];static GGraph graph;static Graphs routes;
static int links[]={1,0,2,1};
static float portals[][3]={{0,0,15},{0,0,15},{15,0,30},{15,0,30}};
static void setup(void)
{
    memset(nodes,0,sizeof nodes);
    nodes[0]=(GNode){.min={-10,-10,-10},.max={10,10,15},.pos={0,0,0},.nlinks=1,.link0=0};
    nodes[1]=(GNode){.min={-10,-10,15},.max={15,10,40},.pos={0,0,30},.nlinks=2,.link0=1};
    nodes[2]=(GNode){.min={15,-10,20},.max={50,10,40},.pos={30,0,30},.nlinks=1,.link0=3};
    graph=(GGraph){.n=3,.nodes=nodes};routes=(Graphs){.nlinks=4,.link=links,.lpos=&portals[0][0]};
}
static Gang group(int kind)
{return (Gang){.active=1,.kind=kind,.type=kind,.par=parameters,.graph=&graph,.dir={0,0,1},.node=0,.route_brake=2};}
static int wall_calls;
static int wall(void *c,const float *a,const float *b){(void)c;(void)a;(void)b;wall_calls++;return 1;}
static void pursuit(void)
{
    Gang g=group(3);g.state=7;g.flags=2;g.speed=1;g.npath=1;g.path[0]=2;
    g.target[2]=12;gang_wall=wall;
    for(int t=0;t<120;t++)assert(riot_approach(&g,0)>=0);
    assert(fabsf(g.pos[0])<.001f && g.pos[2]>4 && g.pos[2]<=12 && g.speed==0 && wall_calls==0);
    /* Reject a step off the graph without changing position or heading. */
    g.pos[0]=49;g.pos[2]=30;g.dir[0]=1;g.dir[2]=0;g.target[0]=100;g.target[2]=30;g.speed=3;
    float before[3],heading[3];memcpy(before,g.pos,12);memcpy(heading,g.dir,12);
    assert(riot_approach(&g,0)<0 && !memcmp(g.pos,before,12) && !memcmp(g.dir,heading,12));
}
static void path(void)
{
    const int families[]={0,3,4,5,6,7,9,23,25};
    for(unsigned i=0;i<sizeof families/sizeof *families;i++) {
        Gang g=group(families[i]);g.state=4;memcpy(g.target,nodes[2].pos,12);
        assert(plan_route(&g,&routes)==1 && g.npath==2);float pt[3];route_point(&g,pt);
        assert(!memcmp(pt,nodes[0].pos,12));g.speed=1;
        assert(follow_target(&g));route_point(&g,pt);assert(!memcmp(pt,portals[0],12));
        /* Entering a destination box alone must not skip its portal. */
        g.pos[0]=3;g.pos[2]=15;g.dir[0]=-1;g.dir[2]=0;
        assert(follow_target(&g) && g.pathi==0);
        memcpy(g.pos,portals[0],12);assert(follow_target(&g));
        assert(g.pathi==1 && g.node==1);route_point(&g,pt);assert(!memcmp(pt,nodes[1].pos,12));
        memcpy(g.pos,pt,12);assert(follow_target(&g));route_point(&g,pt);assert(!memcmp(pt,portals[2],12));
        memcpy(g.pos,pt,12);assert(!follow_target(&g) && g.node==2 && g.pathi==g.npath);
        /* Already beyond the centre: do not turn around to visit it. */
        g=group(families[i]);g.pos[2]=5;memcpy(g.target,nodes[2].pos,12);
        assert(plan_route(&g,&routes)==1);route_point(&g,pt);assert(!memcmp(pt,portals[0],12));
    }
}
static void kept_route(void)
{
    /* 06e36c searches only when the target's node differs from the one the
       last plan led to: a squad on a route keeps its place in it. */
    const int families[]={3,7};
    for(unsigned i=0;i<sizeof families/sizeof *families;i++) {
        Gang g=group(families[i]);g.state=4;memcpy(g.target,nodes[2].pos,12);
        assert(plan_route(&g,&routes)==1 && g.npath==2 && g.plan_dst==2);
        float pt[3];g.speed=1;
        assert(follow_target(&g));
        memcpy(g.pos,portals[0],12);assert(follow_target(&g) && g.pathi==1 && g.node==1);
        g.target[0]+=3; /* still in node 2 */
        assert(plan_route(&g,&routes)==1 && g.npath==2 && g.pathi==1);
        route_point(&g,pt);assert(!memcmp(pt,nodes[1].pos,12));
        /* State 3 names the node by position; the route goes on from its own. */
        g.node=0;
        assert(plan_route(&g,&routes)==1 && g.pathi==1);
        route_point(&g,pt);assert(!memcmp(pt,nodes[1].pos,12));
        g.node=1;
        /* A target in another node is planned afresh. */
        memcpy(g.target,nodes[0].pos,12);
        assert(plan_route(&g,&routes)==1 && g.plan_dst==0 && g.npath==1 && g.pathi==0 && g.path[0]==0);
        /* The last portal behind it, the squad heads for the last centre and stops there. */
        g=group(families[i]);g.state=4;g.speed=1;memcpy(g.target,nodes[1].pos,12);g.target[2]=38;
        assert(plan_route(&g,&routes)==1 && g.npath==1);
        assert(follow_target(&g));memcpy(g.pos,portals[0],12);
        assert(!follow_target(&g) && g.node==1 && g.pathi==g.npath);
        assert(plan_route(&g,&routes)==0 && g.npath==0);
    }
    /* Onishima in his target's node is left a ring of that node's centre (08618c, 0875a0). */
    Gang chief=group(17);chief.mode=2;memcpy(chief.target,nodes[0].pos,12);chief.target[0]=4;
    assert(plan_route(&chief,&routes)==0 && chief.npath==1 && chief.pathi==1 && chief.path[0]==0);
    float centre[3];route_point(&chief,centre);assert(!memcmp(centre,nodes[0].pos,12));
    Gang squad=group(3);memcpy(squad.target,chief.target,12);
    assert(plan_route(&squad,&routes)==0 && squad.npath==0);
}
/* A ring of three nodes beside the only way out: 0 links 1, 2 and 3; 1 and 2
   link each other; 3 leads to 4. Node 1's entry lies nearest the target. */
static GNode loop_nodes[5];
static int loop_links[]={1,2,3, 0,2, 1,0, 0,4, 3};
static float loop_portals[][3]={{10,0,0},{0,0,10},{-10,0,0}, {10,0,0},{15,0,10}, {15,0,10},{0,0,10}, {-10,0,0},{-30,0,0}, {-30,0,0}};
static void start_node(void)
{
    /* 06e520 scans the ring from its head, the node the search set out from:
       a route never leads back through it. */
    loop_nodes[0]=(GNode){.min={-10,-10,-10},.max={10,10,10},.pos={0,0,0},.nlinks=3,.link0=0};
    loop_nodes[1]=(GNode){.min={10,-10,-10},.max={20,10,10},.pos={15,0,0},.nlinks=2,.link0=3};
    loop_nodes[2]=(GNode){.min={-10,-10,10},.max={20,10,20},.pos={5,0,15},.nlinks=2,.link0=5};
    loop_nodes[3]=(GNode){.min={-30,-10,-10},.max={-10,10,10},.pos={-20,0,0},.nlinks=2,.link0=7};
    loop_nodes[4]=(GNode){.min={90,-10,-10},.max={110,10,10},.pos={100,0,0},.nlinks=1,.link0=9};
    graph=(GGraph){.n=5,.nodes=loop_nodes};routes=(Graphs){.nlinks=10,.link=loop_links,.lpos=&loop_portals[0][0]};
    const int families[]={3,7};
    for(unsigned i=0;i<sizeof families/sizeof *families;i++) {
        Gang g=group(families[i]);g.state=4;memcpy(g.target,loop_nodes[4].pos,12);
        assert(plan_route(&g,&routes)==1);
        assert(g.npath==2 && g.path[0]==3 && g.path[1]==4);
    }
}
static void graph_exit(void)
{
    const int families[]={0,3,4,5,6,9,21,23,25};
    for(unsigned i=0;i<sizeof families/sizeof *families;i++) {
        Gang g=group(families[i]);g.state=4;g.npath=2;g.pathi=1;g.speed=2;
        gang_player_graph(&g,NULL);
        assert(!g.graph && !g.npath && !g.pathi && g.node==-1);
        float before[3];memcpy(before,g.pos,12);
        assert(riot_approach(&g,0)<0 && !memcmp(before,g.pos,12));
        gang_player_graph(&g,&graph);assert(g.graph==&graph && g.node==-1);
    }
    /* 071890 and 07178c: with the player on no graph a trooper squad keeps
       its graph, its route and its state. Another graph still replaces them. */
    Gang g=group(7);g.state=4;g.npath=2;g.pathi=1;g.plan_dst=2;g.speed=2;
    gang_player_graph(&g,NULL);
    assert(g.graph==&graph && g.npath==2 && g.pathi==1 && g.node==0 && g.plan_dst==2 && g.state==4);
    GGraph other=graph;
    gang_player_graph(&g,&other);
    assert(g.graph==&other && !g.npath && !g.pathi && g.node==-1 && g.plan_dst==-1 && g.state==3);
}
static void filed_graph(void)
{
    /* 070054 files the player's node once the squads have run: in each tick
       they are told the graph of the tick before, none in the first. */
    GangCombat combat={0};GGraph other=graph;
    assert(!gang_filed_graph(&combat,&graph));
    assert(gang_filed_graph(&combat,NULL)==&graph);
    assert(!gang_filed_graph(&combat,&other));
    assert(gang_filed_graph(&combat,&other)==&other);
}
static void wall_route(void)
{
    Gang g=group(3);g.state=4;g.speed=1;g.target[2]=12;gang_wall=wall;
    follow_target(&g);assert(wall_calls==0 && fabsf(g.pos[0])<.001f && g.pos[2]>.99f);
}
int main(int argc,char **argv)
{
    assert(argc==2);setup();
    if(!strcmp(argv[1],"pursuit"))pursuit();
    else if(!strcmp(argv[1],"path"))path();
    else if(!strcmp(argv[1],"graph"))graph_exit();
    else if(!strcmp(argv[1],"kept"))kept_route();
    else if(!strcmp(argv[1],"start"))start_node();
    else if(!strcmp(argv[1],"filed"))filed_graph();
    else if(!strcmp(argv[1],"wall"))wall_route();
    else assert(0);
    return 0;
}
