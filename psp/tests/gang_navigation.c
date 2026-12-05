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
    /* The squads are handed the last graph that held the player: with the
       player on none each keeps its graph, its route and its state (071890
       walks the route on until its check comes up, 07178c brakes). Another
       graph replaces them. */
    const int families[]={0,3,4,5,6,7,9,21,23,25};
    for(unsigned i=0;i<sizeof families/sizeof *families;i++) {
        Gang g=group(families[i]);g.state=4;g.npath=2;g.pathi=1;g.plan_dst=2;g.speed=2;
        gang_player_graph(&g,&graph);
        assert(g.graph==&graph && g.npath==2 && g.pathi==1 && g.node==0 && g.plan_dst==2 && g.state==4);
        GGraph other=graph;
        gang_player_graph(&g,&other);
        assert(g.graph==&other && !g.npath && !g.pathi && g.node==-1 && g.plan_dst==-1);
        assert(g.state==(families[i]==6?2:3));
    }
    /* Onishima reads the same graph (085ba0); he plans again by himself. */
    Gang chief=group(17);chief.mode=2;chief.state=4;chief.npath=2;chief.pathi=1;chief.plan_dst=2;
    GGraph other=graph;
    gang_player_graph(&chief,&graph);assert(chief.graph==&graph && chief.npath==2 && chief.plan_dst==2);
    gang_player_graph(&chief,&other);
    assert(chief.graph==&other && !chief.npath && !chief.pathi && chief.node==-1 && chief.plan_dst==-1 && chief.state==4);
    /* A mission without a graph: a squad has none and does not step. */
    Gang g=group(3);g.state=4;g.npath=2;g.pathi=1;g.speed=2;
    gang_player_graph(&g,NULL);
    assert(!g.graph && !g.npath && !g.pathi && g.node==-1);
    float before[3];memcpy(before,g.pos,12);
    assert(riot_approach(&g,0)<0 && !memcmp(before,g.pos,12));
}
static void held_graph(void)
{
    static GNode far_node={.min={400,-10,-10},.max={600,10,10},.pos={500,0,0}};
    GGraph other={.n=1,.nodes=&far_node};
    Graphs set=routes;set.area[2]=(GArea){.ngraphs=1,.g=&graph};
    GangCombat combat={0};int off=0;
    const float on[3]={0,0,0},there[3]={500,0,0},nowhere[3]={900,0,0};
    /* 03c140: a mission starts on the first graph of the player's area. */
    assert(gang_player_route(&combat,&set,2,NULL,nowhere,&off)==&graph && off);
    /* 03c254 looks every fourth update only: the graph the player has moved
       to is taken up then. 070054 files the node once the squads have run,
       so they are told of it one update later. */
    assert(gang_player_route(&combat,&set,2,&other,there,&off)==&graph && off);
    assert(gang_player_route(&combat,&set,2,&other,there,&off)==&graph && off);
    assert(gang_player_route(&combat,&set,2,&other,there,&off)==&other && off);
    assert(gang_player_route(&combat,&set,2,&other,there,&off)==&other && !off);
    /* With the player on no graph the last one stays; the squads are told
       the player has no node, one update late again. */
    assert(gang_player_route(&combat,&set,2,NULL,nowhere,&off)==&other && !off);
    assert(gang_player_route(&combat,&set,2,NULL,nowhere,&off)==&other && off);
    assert(gang_player_route(&combat,&set,2,NULL,nowhere,&off)==&other && off);
    assert(gang_player_route(&combat,&set,2,NULL,nowhere,&off)==&other && off);
    /* Back on the first graph between two looks: no node until the look. */
    assert(gang_player_route(&combat,&set,2,&graph,on,&off)==&other && off);
    assert(gang_player_route(&combat,&set,2,&graph,on,&off)==&other && off);
    assert(gang_player_route(&combat,&set,2,&graph,on,&off)==&graph && off);
    assert(gang_player_route(&combat,&set,2,&graph,on,&off)==&graph && !off);
    /* An area without a graph: the first graph of the last area that has one. */
    GangCombat next={0};
    assert(gang_player_route(&next,&set,0,NULL,nowhere,&off)==&graph && off);
    GangCombat none={0};
    assert(!gang_player_route(&none,NULL,0,NULL,nowhere,&off) && off);
}
static void wall_route(void)
{
    Gang g=group(3);g.state=4;g.speed=1;g.target[2]=12;gang_wall=wall;
    follow_target(&g);assert(wall_calls==0 && fabsf(g.pos[0])<.001f && g.pos[2]>.99f);
}
static void graph_offset(void)
{
    /* 22f2e0: a place is tested in the graph's own frame, turned by the
       matrix first and moved by the graph's offset afterwards. The prepared
       file carries the offset as the fourth number of each row. */
    GNode box={.min={0,0,0},.max={10,10,10}};
    GGraph plain={.n=1,.nodes=&box};
    const float inside[3]={5,5,5},outside[3]={5,35,5};
    assert(graph_node_at(&plain,inside)==0 && graph_node_at(&plain,outside)<0);
    assert(graph_node_at(NULL,inside)<0);
    /* Moved only: the box is found thirty higher in the world. */
    GGraph moved={.n=1,.has_xf=1,.xf={1,0,0,0, 0,1,0,-30, 0,0,1,0},.nodes=&box};
    assert(graph_node_at(&moved,inside)<0 && graph_node_at(&moved,outside)==0);
    const float low[3]={5,29.5f,5},high[3]={5,40,5},top[3]={5,39.5f,5};
    assert(graph_node_at(&moved,low)<0 && graph_node_at(&moved,high)<0 && graph_node_at(&moved,top)==0);
    /* A quarter turn, then the move: the graph's x is the world's z less
       100, and its z the reverse of the world's x plus 7. */
    GGraph turned={.n=1,.has_xf=1,.xf={0,0,-1,-100, 0,1,0,0, 1,0,0,7},.nodes=&box};
    const float there[3]={2,5,104},turned_only[3]={-5,5,4},moved_only[3]={104,5,-2};
    assert(graph_node_at(&turned,there)==0);
    assert(graph_node_at(&turned,turned_only)<0 && graph_node_at(&turned,moved_only)<0);
    const float edge[3]={-3.5f,5,104},past[3]={7.5f,5,104};
    assert(graph_node_at(&turned,edge)<0 && graph_node_at(&turned,past)<0);
}
int main(int argc,char **argv)
{
    assert(argc==2);setup();
    if(!strcmp(argv[1],"pursuit"))pursuit();
    else if(!strcmp(argv[1],"path"))path();
    else if(!strcmp(argv[1],"graph"))graph_exit();
    else if(!strcmp(argv[1],"kept"))kept_route();
    else if(!strcmp(argv[1],"start"))start_node();
    else if(!strcmp(argv[1],"held"))held_graph();
    else if(!strcmp(argv[1],"wall"))wall_route();
    else if(!strcmp(argv[1],"offset"))graph_offset();
    else assert(0);
    return 0;
}
