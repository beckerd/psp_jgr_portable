/* Shared ground navigation; no decoded game data. Included by gang.c. */
#include "gang_cost.h"
int graph_node_at(const GGraph *g, const float *pos)
{
    GANG_COST_SCOPE(cost,GANG_COST_NAV);
    if (!g) return -1;
    float p[3] = { pos[0], pos[1], pos[2] };
    if (g->has_xf) {
        /* 22f2e0: the graph carries a matrix and the position is tested in
           its frame, turned first and then moved by the graph's offset
           (m[3], m[7], m[11] in the prepared file). */
        const float *m = g->xf; float x = pos[0], y = pos[1], z = pos[2];
        p[0] = m[0] * x + m[4] * y + m[8] * z + m[3]; p[1] = m[1] * x + m[5] * y + m[9] * z + m[7]; p[2] = m[2] * x + m[6] * y + m[10] * z + m[11];
    }
    for (int i = 0; i < g->n; i++) {
        const GNode *nd = &g->nodes[i];
        if (nd->min[0] <= p[0] && p[0] < nd->max[0] && nd->min[1] <= p[1] && p[1] < nd->max[1] && nd->min[2] <= p[2] && p[2] < nd->max[2]) return i;
    }
    return -1;
}
/* path descriptor chain (rec +0x90: {node, waypoint*, flag, next*}; 0x8c2c54f0 marks the head).
   070bc4 gives a route a ring of 64 descriptors, two for each hop. */
#define PATH_MAX 32
static int path_search(const Graphs *G, const GGraph *g, const float *target, int start, int cur, int prev, int dst, int *out, int depth)
{
    /* FUN_8c06e520: from `cur` try the links (skipping `prev`); a link to `dst` ends the path; otherwise the three links nearest to the
       target (by their entry points) are tried depth-first in order; cycles through nodes already on the path are skipped.
       The scan for those starts at the head of the ring, whose first descriptor is the node the search set out from, so a
       route never leads back through `start`. A ring that is used up ends the search with what it holds. */
    if (depth >= PATH_MAX - 1) { out[depth] = -1; return 1; }
    const GNode *nd = &g->nodes[cur]; float best[3] = { -1.f, -1.f, -1.f }; int bnode[3] = { -1, -1, -1 };
    for (int k = 0; k < nd->nlinks; k++) {
        int ln = G->link[nd->link0 + k]; if (ln == prev || ln < 0 || ln >= g->n) continue;
        if (ln == dst) { out[depth] = dst; out[depth + 1] = -1; return 1; }
        int onpath = ln == start; for (int j = 0; j < depth; j++) if (out[j] == ln) onpath = 1; if (onpath) continue;
        const float *lp = &G->lpos[3 * (nd->link0 + k)];
        float d = (target[0] - lp[0]) * (target[0] - lp[0]) + (target[1] - lp[1]) * (target[1] - lp[1]) + (target[2] - lp[2]) * (target[2] - lp[2]);
        for (int i = 0; i < 3; i++) { if (best[i] < 0.f || d < best[i]) { for (int j = 2; j > i; j--) { best[j] = best[j - 1]; bnode[j] = bnode[j - 1]; } best[i] = d; bnode[i] = ln; break; } }
    }
    for (int i = 0; i < 3; i++) {
        if (bnode[i] < 0) return 0;
        out[depth] = bnode[i];
        if (path_search(G, g, target, start, bnode[i], cur, dst, out, depth + 1)) return 1;
    }
    return 0;
}
/* 06e520/06e7f4 keep both the node centre and the authored link portal.
   The final centre is a sentinel for 071f40: direct approach takes over
   once its entry portal is reached. Other route controllers keep their
   existing cursor representation. */
static int formation_route(const Gang *g)
{return gang_police_pursuit(g) || g->kind==4 || g->kind==6 || g->kind==9 || g->kind==25 || gang_para_squad(g);}
/* 071260's leader in full (distance, engage gate, recovery, regroup, and
   the stride 07283c that every step of it goes through): the mobile police,
   the moving Kidoutai, the flame troops (079a7c and 07d9e8 install it too)
   and the parachute troops. Kairiki's leader is 08ba30. */
static int formation_leader(const Gang *g)
{return gang_police_pursuit(g) || g->kind==4 || g->kind==9 || g->kind==25 || gang_para_squad(g);}
/* Onishima plans through 06e36c too (08618c) and walks the same ring of
   portal and centre points (0875a0). */
static int route_ring(const Gang *g)
{return formation_route(g) || g->mode==2 || g->mode==9;}
/* 071f40 reads the node from the descriptor it is heading for, never from
   where the group stands: state 3 sets the group's node by position while
   a kept route carries on from its own cursor. */
static int route_cursor_valid(const Gang *g)
{return g->graph && g->route_node>=0 && g->route_node<g->graph->n;}
static const float *route_portal(const Gang *g)
{
    if(!g->routes || !route_cursor_valid(g) || g->pathi>=g->npath)return NULL;
    const GNode *node=g->graph->nodes+g->route_node;
    for(int k=0;k<node->nlinks;k++) {
        int at=node->link0+k;
        if(at>=0 && at<g->routes->nlinks && g->routes->link[at]==g->path[g->pathi])return g->routes->lpos+3*at;
    }
    return NULL;
}
static void route_begin(Gang *g,const Graphs *routes)
{
    g->routes=routes;g->route_phase=0;g->route_node=g->node;
    if(!route_ring(g))return;
    const float *portal=route_portal(g);
    if(portal) {
        const float *centre=g->graph->nodes[g->route_node].pos;float dot=0;
        for(int k=0;k<3;k++)dot+=(centre[k]-g->pos[k])*(portal[k]-g->pos[k]);
        if(dot<0)g->route_phase=1; /* already beyond the first centre */
    }
}
/* FUN_8c06e36c: 0 = the target is in the group's node (go straight), 1 = a path to the target's node is in place, 2 = target off the graph.
   The search (FUN_8c06e7f4) runs only when the target's node differs from the one the last plan led to (rec +0xe4): a squad
   keeps the route it is on while its target stays in the same node. Routes owned by the other controllers, whose cursors
   cannot resume, are searched each time as before. */
static int plan_route(Gang *g, const Graphs *G)
{
    GANG_COST_SCOPE(cost,GANG_COST_NAV);
    int tn = graph_node_at(g->graph, g->target);
    if (tn < 0) { g->npath = 0; g->plan_dst = -1; return 2; }
    if (tn == g->node) {
        g->npath = 0; g->plan_dst = tn;
        /* 06e36c leaves a ring of this node's centre alone. Onishima walks to it (0875a0) when a later plan
           finds him outside the node with the target still in it. */
        if (g->mode == 2) { g->path[0] = tn; g->npath = g->pathi = 1; g->routes = G; g->route_node = tn; g->route_phase = 0; }
        return 0;
    }
    if (g->node < 0) { g->npath = 0; g->plan_dst = -1; return 2; }
    if (route_ring(g) && g->plan_dst == tn && g->npath > 0 && g->routes == G && route_cursor_valid(g)) return 1;
    int path[PATH_MAX]; int ok = path_search(G, g->graph, g->target, g->node, g->node, -1, tn, path, 0);
    g->npath = 0;
    if (ok) { for (int i = 0; i < PATH_MAX && path[i] >= 0; i++) g->path[g->npath++] = path[i]; }
    else { g->path[0] = g->node; g->npath = 1; }
    g->plan_dst = tn;
    g->pathi = 0; route_begin(g,G); return 1;
}
/* 06f1d0: departure tries the three links farthest from the player,
   looking three nodes ahead, skipping only the immediately previous node. */
static int departure_search(const Graphs *G,const GGraph *graph,const float *player,int cur,int prev,int *out,int depth)
{
    if(depth>=3)return 1;
    if(!G || !graph || cur<0 || cur>=graph->n)return 0;
    const GNode *node=graph->nodes+cur;float best[3]={-1,-1,-1};int links[3]={-1,-1,-1};
    for(int k=0;k<node->nlinks;k++) {
        int at=node->link0+k;if(at<0 || at>=G->nlinks)continue;
        int next=G->link[at];if(next==prev || next<0 || next>=graph->n)continue;
        const float *p=G->lpos+at*3;float d=0;
        for(int j=0;j<3;j++){float v=p[j]-player[j];d+=v*v;}
        for(int j=0;j<3;j++)if(best[j]<0 || d>best[j]) {
            for(int n=2;n>j;n--){best[n]=best[n-1];links[n]=links[n-1];}
            best[j]=d;links[j]=next;break;
        }
    }
    for(int k=0;k<3 && links[k]>=0;k++) {
        out[depth]=links[k];if(departure_search(G,graph,player,links[k],cur,out,depth+1))return 1;
    }
    return 0;
}
static int plan_departure(Gang *g,const Graphs *G,const float *player)
{
    GANG_COST_SCOPE(cost,GANG_COST_NAV);
    float d=0;for(int j=0;j<3;j++){float v=g->pos[j]-player[j];d+=v*v;}
    g->npath=g->pathi=0;g->plan_dst=-1;
    if((g->flags&0x100) || d>g->par[16]*g->par[16] || !g->graph)return 0;
    g->node=graph_node_at(g->graph,g->pos);
    if(!departure_search(G,g->graph,player,g->node,-1,g->path,0))return 0;
    g->npath=3;g->target_player=0;memcpy(g->target,g->graph->nodes[g->path[2]].pos,12);
    g->flags&=~0x12;route_begin(g,G);return 1;
}
/* 06e520 closes a route with the centre of its last node. A kept route
   meets it once the last portal is behind and the group is not yet inside. */
static int route_final_centre(const Gang *g)
{return route_ring(g) && g->npath>0 && g->pathi==g->npath && route_cursor_valid(g);}
/* the point the group drives to: the next path node's waypoint (node +0x18), or the target itself when in the same node */
static void route_point(const Gang *g, float *pt)
{
    if (g->npath > 0 && g->pathi < g->npath) {
        const float *portal=route_ring(g) && g->route_phase?route_portal(g):NULL;
        int node=route_ring(g) && route_cursor_valid(g)?g->route_node:route_ring(g)?g->node:g->path[g->pathi];
        memcpy(pt,portal?portal:g->graph->nodes[node].pos,12);
    } else if(route_final_centre(g))memcpy(pt,g->graph->nodes[g->route_node].pos,12);
    else memcpy(pt,g->target,12);
}
/* FUN_8c06da4c: turn the heading toward the target direction by at most `maxturn` BAM per tick */
static void steer(float *dir, const float *delta, int maxturn)
{
    float ty = atan2f(delta[0], delta[2]), cy = atan2f(dir[0], dir[2]), d = ty - cy;
    while (d > 3.14159265f) d -= 6.2831853f;
    while (d < -3.14159265f) d += 6.2831853f;
    float mx = maxturn * (6.2831853f / 65536.f); if (d > mx) d = mx; if (d < -mx) d = -mx;
    cy += d; dir[0] = sinf(cy); dir[2] = cosf(cy);
}
/* FUN_8c071f40: steer toward the current route point and advance by the speed; returns 0 when the route point is reached
   (the speed law of FUN_8c0720dc is measured from the Flycast gang trace, see NOTES) */
/* The leader steps from a place of its own (+0x80), which 072618 brings back
   to the squad's place only when it publishes a stride. A squad that was
   stopped from outside with a stride queued (072618 and 07283c pass over a
   squad without speed) keeps that place: its next step and its distance to the
   target are taken from there. */
static const float *route_origin(const Gang *g)
{return g->route_stride.held?g->route_stride.goal:g->pos;}
static int follow_target(Gang *g)
{
    if(formation_route(g) && !g->graph)return 0;
    float pt[3]; route_point(g, pt);
    float from[3],published[3];memcpy(from,route_origin(g),sizeof from);memcpy(published,g->pos,sizeof published);
    float delta[3] = { pt[0] - from[0], 0.f, pt[2] - from[2] }; float d2 = delta[0] * delta[0] + delta[2] * delta[2];
    float level=1.f,rise=0.f;
    if(g->type==7 || formation_route(g) || g->kind==21) {
        /* 0720dc/0723bc: source BAM turn and graph-contained candidate.
           The route proxy is not a wall capsule; members own wall contact. */
        int a[3]={0,(int)lrintf(atan2f(g->dir[0],g->dir[2])*10430.378350470453f)&65535,0};
        int wanted[3]={0,a[1],0};
        if(g->kind==6) {
            /* 08c278, Kairiki's own follow, leaves the height in: the route
               points lie above the floor, so the heading pitches up to them
               (06da4c turns pitch and yaw alike), the step is shorter along
               the floor and the leader's own place rises by the rest. */
            delta[1]=pt[1]-from[1];wanted[0]=g->route_stride.pitch;
            heli_vector_angles(delta,wanted);
            g->route_stride.pitch=heli_turn(g->route_stride.pitch,wanted[0],(int)g->par[P_MAXTURN]);
            level=heli_cos(g->route_stride.pitch);rise=heli_sin(g->route_stride.pitch)*g->speed;
        } else heli_vector_angles(delta,wanted);
        a[1]=heli_turn(a[1],wanted[1],(int)g->par[P_MAXTURN]);
        g->dir[0]=heli_sin(a[1]);g->dir[2]=heli_cos(a[1]);
        float next[3]={from[0]+g->dir[0]*g->speed,from[1],from[2]+g->dir[2]*g->speed};
        if(g->state==5 || g->state==7) {
            if(graph_node_at(g->graph,next)<0)return 0;
        }
    } else {
        steer(g->dir,delta,(int)g->par[P_MAXTURN]);
        if(gang_wall) {
            float a[3]={g->pos[0],g->pos[1]+6.f,g->pos[2]};
            float b[3]={a[0]+g->dir[0]*8.f,a[1],a[2]+g->dir[2]*8.f};
            if(gang_wall(g_wall_ctx,a,b)) {
                float yaw=atan2f(g->dir[0],g->dir[2])+.5f;
                g->dir[0]=sinf(yaw);g->dir[2]=cosf(yaw);
            }
        }
    }
    g->pos[0] = from[0] + g->dir[0] * level * g->speed; g->pos[1] = from[1]; g->pos[2] = from[2] + g->dir[2] * level * g->speed;
    if(g->kind==6)g->pos[1]+=rise;
    else if(formation_route(g))g->pos[1]+=g->vy;
    g->route_stride.held=0;
    if (g->npath > 0 && g->pathi < g->npath) {
        if(formation_route(g)) {
            /* 071f40 keeps the squad's place of this tick, not the one it
               steps to, as the last one inside the graph. */
            if(graph_node_at(g->graph,published)>=0)memcpy(g->lastnode,published,12);
            if(d2<=g->speed*g->speed) {
                /* The group takes the node of the descriptor it has reached. */
                if(g->route_phase || !route_portal(g)) {
                    g->node=g->route_node=g->path[g->pathi++];g->route_phase=0;
                } else {if(route_cursor_valid(g))g->node=g->route_node;g->route_phase=1;}
            }
            return g->pathi<g->npath;
        }
        int here = graph_node_at(g->graph, g->pos);
        if (here >= 0) memcpy(g->lastnode, g->graph->nodes[here].pos, 12);
        if (g->kind==21 ? d2<=g->speed*g->speed : (here == g->path[g->pathi] || d2 < 6.f * 6.f)) { g->pathi++; }
        return g->pathi < g->npath;
    }
    if(route_final_centre(g)) {
        /* The route ends here: nothing is left to head for. */
        if(graph_node_at(g->graph,published)>=0)memcpy(g->lastnode,published,12);
        if(d2>g->speed*g->speed)return 1;
        g->node=g->route_node;g->npath=g->pathi=0;g->speed=0;return 0;
    }
    return d2 > 4.f * 4.f;
}
static void accelerate(Gang *g, float limit)
{
    if(g->speed<limit)g->speed=fminf(limit,g->speed+g->par[P_ACC]);
    /* 0728f8: a linked squad behind its slot gets another increment and
       a higher cap. Once in position it adopts the preceding squad's pace. */
    if(g->formation_lead && formation_leader(g)) {
        if(g->flags&0x40)g->speed=g->formation_lead->speed;
        else g->speed=fminf(limit+g->par[5],g->speed+g->par[P_ACC]);
    }
}
static void decelerate(Gang *g) { if (g->speed > 0.f) { g->speed -= g->par[P_DEC]; if (g->speed < 0.f) g->speed = 0.f; } }

static float riot_approach(Gang *g,float player_speed)
{
    /* 0720dc: approach the linked tail/player, preserving the heading when
       the next point is outside the navigation graph. This is independent
       of the patrol waypoint cursor (071f40). */
    const float *p=g->par;
    float from[3];memcpy(from,route_origin(g),sizeof from);
    float delta[3]={g->target[0]-from[0],0,g->target[2]-from[2]};
    float distance=hypotf(delta[0],delta[2]);
    float speed=g->formation_lead?g->formation_lead->speed:fabsf(player_speed);
    if(g->flags&0x10000)decelerate(g);
    else if(distance<p[g->formation_lead?10:11]) {
        if(distance<g->route_brake){g->route_brake=p[13];g->speed=fminf(distance,fminf(speed,p[4]));}
        else {g->route_brake=p[12];if(g->speed>speed)g->speed=fmaxf(speed,g->speed-p[7]);}
    } else {g->route_brake=p[12];accelerate(g,p[g->flags&2?4:3]);}
    int a[3]={0,(int)lrintf(atan2f(g->dir[0],g->dir[2])*10430.378350470453f)&65535,0},wanted[3]={0,a[1],0};
    heli_vector_angles(delta,wanted);a[1]=heli_turn(a[1],wanted[1],(int)p[21]);
    float sx=heli_sin(a[1]),cz=heli_cos(a[1]);
    float next[3]={from[0]+sx*g->speed,from[1]+g->vy,from[2]+cz*g->speed};
    int node=graph_node_at(g->graph,next);if(node<0)return -1.f;
    memcpy(g->lastnode,g->pos,12);memcpy(g->pos,next,12);g->node=node;g->route_stride.held=0;
    g->dir[0]=sx;g->dir[2]=cz;
    return distance-g->speed;
}
