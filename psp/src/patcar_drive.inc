/* Local to gang.c. The route vehicles, one per group: PatCar (group type
   11), Bike (12) and Benz (14).

   Source order per frame (07f770, 083130 and 0aca78 create the route task
   before the unit):
     route task 072adc, shared: pre-hook, state 072b8c/072cd8/072f30 or the
       coast hook, post-hook, parked bit to the parent;
     unit task: action table, state table, bodies.
               pre-hook  post-hook  coast   actions  states  crash
       PatCar  07f2dc    07f4f8     07f664  080c10   081454  0812b4
       Bike    082cb4    082eb8     083024  083e50   084664  0844b8
       Benz    0ac5c0    0ac800     0ac96c  0addf4   0aad60  0ae3d8
   The hooks are one code apart from task offsets and the nine route
   parameters (1b8ad0, 1b8de8, 1c9aa8) are the same numbers. The Benz unit
   is the PatCar's with the differences marked below; the Bike has its own
   action and state tables.

   Angles stay BAM task words; float yaw is only the renderer boundary.
   Not carried over: the extra ground probes of 0801ec/08059c, 083964 and
   0ad3d0 (body pitch and roll), sounds, the PatCar's swapped wreck model
   and its flying part, the two overlay trees a car's draw adds (07fd8c /
   0acf98: task +f4, and +f8 scaled and blended), the Bike's overlay clips,
   a contact between a Bike and a car (attributes 31 and 30; no mission has
   both on the road), the PatCar's and the Bike's own parked solids (no
   route that a script starts leaves one parked for longer than a frame).
   The Benz does get its parked solid: gang_route_solid in gang.h. */
#define PATCAR_ACC 0.0617283992f   /* 1b8ad0 +00 */
#define PATCAR_DEC 0.154320985f    /* +04 */
#define PATCAR_GRAVITY 0.4f        /* +08 */
#define PATCAR_ARRIVE 10.f         /* +14 */
#define PATCAR_TURN 0x0aaa         /* +18 */
#define PATCAR_SWEEP 1.33333337f   /* +1c */
#define PATCAR_TURN_STEP 0x40      /* +20 */
#define PATCAR_RISE 2.77777791f    /* 07f4e8 */
#define PATCAR_FALL -40.f          /* port only: see patcar_route */
#define PATCAR_SETTLE 0.001f       /* port only: see patcar_prehook */
/* 0b6f24 registers the body as a box: its extents, the node's place from
   the vehicle's origin (which is near the front of a car) and the contact
   attribute. Reach encloses the box from the node. */
typedef struct {float x,low,high,back,front,y,z,reach;int attribute;} RouteBody;
static const RouteBody route_body[2]={
    /* PatCar bank node 1a4c8 and Benz bank node 161d8: the same numbers. */
    {9.89999962f,-0.0578299984f,12.8864393f,-25.3917389f,19.8207989f,0.f,-11.4073591f,31.f,30},
    /* Bike bank node 23810. */
    {4.0039997f,-3.1625798f,6.4755797f,-4.31097f,18.93376f,3.1230698f,-5.981f,21.f,31}};
static const RouteBody *route_box(const Gang *g){return route_body+(g->kind==12);}

static unsigned short patcar_clip[3][17]; /* frames of each unit state's clip */
static unsigned patcar_serial;
static int route_index(int kind){return kind==12 ? 1:kind==14 ? 2:0;}
static unsigned route_frames(const Gang *g,int state)
{return patcar_clip[route_index(g->kind)][(unsigned)state<17 ? state:0];}

void gang_patcar_clips(int kind,const unsigned short frames[17])
{memcpy(patcar_clip[route_index(kind)],frames,sizeof patcar_clip[0]);}

static void patcar_direction(const int *a,float *d) /* 104300 */
{
    float cp=heli_cos(a[0]);
    d[0]=heli_sin(a[1])*cp;d[1]=heli_sin(a[0]);d[2]=heli_cos(a[1])*cp;
}
static void patcar_face(int *a,const float *v,int limit) /* 06da4c */
{
    if(fabsf(v[0])<.1f && fabsf(v[2])<.1f)return;
    int t[3]={a[0],a[1],0};heli_vector_angles(v,t);
    a[0]=heli_turn(a[0],t[0],limit);a[1]=heli_turn(a[1],t[1],limit);a[2]=0;
}
static void patcar_brake_plan(Gang *g) /* 073164 */
{
    PatCarState *c=&g->m[0].patcar;
    int n=(int)ceilf((g->speed-g->wp_speed[g->wpi])/PATCAR_DEC);
    /* The source converts the count through unsigned. A negative count
       gives a distance below any the car can be at: it never brakes. */
    if(n<0){c->brake_distance=-1.f;return;}
    float frames=(float)(n+1);
    c->brake_distance=(g->speed-(PATCAR_DEC*.5f)*frames)*frames;
}
static void patcar_speed(Gang *g,float distance) /* 072d70 */
{
    float target=g->wp_speed[g->wpi];
    if(!(distance>g->m[0].patcar.brake_distance) && g->speed>target) {
        g->speed-=PATCAR_DEC;if(target>g->speed)g->speed=target;
    }
    if(target>g->speed) {
        g->speed+=PATCAR_ACC;if(g->speed>target)g->speed=target;
        g->flags|=0x40000;
    } else g->flags&=~0x40000;
}
static int patcar_steer(Gang *g,int *local,const float *delta,float distance) /* 072e30 */
{
    PatCarState *c=&g->m[0].patcar;
    memcpy(local,c->angles,sizeof c->angles);
    if(PATCAR_ARRIVE>distance)return 1;
    if(g->flags&0x80)return 0;
    int target[3]={local[0],local[1],0};patcar_face(target,delta,0x8000);
    int d=abs((int16_t)(target[1]-local[1]));
    if(c->turn_rate>d)c->turn_rate=d;
    else if(PATCAR_TURN>c->turn_rate) {
        c->turn_rate=heli_turn(c->turn_rate,d,g->flags&0x800000 ? PATCAR_TURN_STEP*2:PATCAR_TURN_STEP);
        if(c->turn_rate>PATCAR_TURN)c->turn_rate=PATCAR_TURN;
    }
    local[0]=heli_turn(local[0],target[0],c->turn_rate);
    local[1]=heli_turn(local[1],target[1],c->turn_rate);
    return 0;
}
static void patcar_plan(Gang *g,const float *dir)
{
    PatCarState *c=&g->m[0].patcar;
    float step=g->flags&0x80 ? g->speed:g->speed*PATCAR_SWEEP;
    c->planned[0]=dir[0]*step+g->pos[0];
    c->planned[1]=g->pos[1]+g->vy;
    c->planned[2]=dir[2]*step+g->pos[2];
}

/* 0812b4 / 0ae3d8 / 0844b8 for a partner of the vehicle's own attribute.
   The Benz keeps no record of the partner it answered last. */
static void patcar_crash(Gang *g)
{
    static const unsigned char turning[4]={9,10,8,7},straight[4]={2,2,6,5};
    PatCarState *c=&g->m[0].patcar;
    if(g->kind==12){c->crash_state=c->side;g->action=18;}
    else {
        c->crash_state=(g->unit_state==14 || g->unit_state==15 ? turning:straight)[c->side&3];
        g->action=14;
    }
    float v[3]={c->push[0],0.f,c->push[1]};
    g->speed=sqrtf(v[0]*v[0]+v[2]*v[2]);
    patcar_face(c->angles,v,0x8000);
    if(g->kind!=14)c->last_contact=c->contact;
    c->contact=0;
}
static void patcar_prehook(Gang *g) /* 07f2dc: consume the segment queued by 07f4f8 */
{
    PatCarState *c=&g->m[0].patcar;
    if(!(g->flags&0x80) && g->speed==0.f && g->vy==0.f)return;
    float old[3];memcpy(old,g->pos,12);
    RivalTerrain t;memset(&t,0,sizeof t);
    if(c->queued && g->combat && g->combat->patcar_terrain) {
        float a[3],b[3];memcpy(a,g->pos,12);memcpy(b,c->planned,12);
        if(g->flags&0x200)for(int j=0;j<3;j++){a[j]+=c->normal[j]*3.f;b[j]-=c->normal[j];}
        else {a[1]+=3.f;b[1]-=1.f;}
        g->combat->patcar_terrain(g->combat->context,a,b,&t);
    }
    int grounded=0;
    if(t.hit) {
        g->pos[0]=t.point[0];g->pos[2]=t.point[2];
        g->flags&=~0x200;memcpy(c->normal,t.normal,12);
        if(t.wall)g->flags|=0x200; /* 06e2b0 types 1, 4, 18, 29 lead the list */
        if(t.floor) {
            /* The height is the FIRST contact's, also when that is a wall. */
            g->pos[1]=t.point[1];g->vy=g->pos[1]-old[1];g->flags&=~0x80;grounded=1;
            c->airborne=0;
            /* Port only. The route's tests for rest are exact (speed and
               vertical speed both zero), and a contact height recomputed
               on a real floor wanders by a unit in the last place for
               ever: a stopped vehicle would never rest and would probe
               every tick. Below a thousandth of a unit it stands still. */
            if(g->speed==0.f && fabsf(g->vy)<PATCAR_SETTLE){g->pos[1]=old[1];g->vy=0.f;}
        }
    }
    if(!grounded) {
        if(g->kind==14){c->normal[0]=0.f;c->normal[1]=1.f;c->normal[2]=0.f;} /* 0ac6d0, Benz only */
        g->vy=c->planned[1]-g->pos[1];g->vy-=PATCAR_GRAVITY;
        if(g->vy>PATCAR_RISE)g->vy=PATCAR_RISE;
        memcpy(g->pos,c->planned,12);g->flags|=0x80;
        if(c->airborne<255)c->airborne++;
    }
    if(c->touched) { /* a non-empty body contact list replaces the heading update */
        if(c->contact)patcar_crash(g);
        return;
    }
    float v[3]={g->pos[0]-old[0],g->pos[1]-old[1],g->pos[2]-old[2]};
    patcar_face(c->angles,v,PATCAR_TURN);
}
static void patcar_init(Gang *g) /* 072b8c */
{
    PatCarState *c=&g->m[0].patcar;
    g->action=g->wp_action[0];g->vy=0.f;g->speed=0.f;g->flags|=0x420000;
    g->wpi=g->nwp>1 ? 1:0;g->next_action=g->wp_action[g->wpi];
    memcpy(c->planned,g->wp[0],12);memcpy(g->pos,g->wp[0],12);
    float delta[3];for(int j=0;j<3;j++)delta[j]=g->wp[g->wpi][j]-g->wp[0][j];
    patcar_face(c->angles,delta,0x8000);
    patcar_brake_plan(g);
    memcpy(g->target,g->wp[g->wpi],12);
    g->state=1;
}
static void patcar_follow(Gang *g) /* 072f30 */
{
    if(g->flags&0x200)return;
    float delta[3]={g->wp[g->wpi][0]-g->pos[0],0.f,g->wp[g->wpi][2]-g->pos[2]};
    float distance=sqrtf(delta[0]*delta[0]+delta[2]*delta[2]);
    if(!(g->flags&0x80))patcar_speed(g,distance);
    int local[3];
    if(patcar_steer(g,local,delta,distance)) {
        g->action=g->wp_action[g->wpi];g->flags|=0x20000;
        if(++g->wpi>=g->nwp)g->wpi=0;
        patcar_brake_plan(g);
        g->next_action=g->wp_action[g->wpi];
        memcpy(g->target,g->wp[g->wpi],12);
    }
    /* No snap onto the entry: the car keeps its own position and heading. */
    float dir[3];patcar_direction(local,dir);patcar_plan(g,dir);
}
static void patcar_coast(Gang *g) /* 07f664 */
{
    PatCarState *c=&g->m[0].patcar;float dir[3];
    patcar_direction(c->angles,dir);
    if(g->flags&0x200) {
        dir[0]=-dir[0];dir[2]=-dir[2];
        patcar_face(c->angles,dir,0x8000);
        g->speed*=.5f;
    }
    patcar_plan(g,dir);
}
static void patcar_route(Gang *g,const float *ppos) /* 072adc */
{
    PatCarState *c=&g->m[0].patcar;
    if(g->flags&0x10000)g->state=3;
    patcar_prehook(g);
    switch(g->state) {
    case 0:patcar_init(g);break;
    case 1: /* 072cd8; the only caller of the trigger test 06e40c */
        if(gang_triggered(g,ppos)){g->speed=g->wp_speed[0];g->flags&=~0x101;g->state=2;}
        break;
    case 2:patcar_follow(g);break;
    default:if(c->coast)patcar_coast(g);break;
    }
    /* 07f4f8 queues nothing for a car at rest. */
    c->queued=(g->flags&0x80) || g->speed!=0.f || g->vy!=0.f;
    /* Port only. A route may leave the level's floor: the three live
       Kogane cars end past the plateau's rim, whose fences are mask 0x40
       and so invisible to the car's mask-3 query. The source car then
       falls until its group is deleted. A hundred frames of uninterrupted
       fall are 2,000 units, more than any level is tall: give the slot
       back instead of probing an ever longer segment each tick. */
    if((g->flags&0x80) && g->vy<PATCAR_FALL)g->flags|=0x20;
    if((g->flags&0x80000) && g->parent_flags)*g->parent_flags|=2;
}

static int patcar_turn(const Gang *g,int action,float *end) /* 081610, 0aaf20; Bike 084824 */
{
    static const short offset[10]={0x2000,-0x2000,0x3000,-0x3000,0x4000,-0x4000,0x6000,-0x6000,0x6000,-0x6000};
    static const unsigned char last[2][10]={{10,10,13,13,16,16,21,21,21,21},{7,7,10,10,13,13,19,19,19,19}};
    if(action<1 || action>10){if(end)*end=0.f;return 0;}
    if(end)*end=last[g->kind==12][action-1];
    return offset[action-1];
}
static void patcar_brake(Gang *g)
{if(g->speed!=0.f){g->speed-=PATCAR_DEC;if(0.f>g->speed)g->speed=0.f;}}
static int patcar_rest(const Gang *g)
{return !(g->flags&0x80) && g->speed==0.f && g->vy==0.f;}
static void patcar_action(Gang *g) /* 080c10, table 1b8bb4; Benz 0addf4, table 1c9ae4 */
{
    PatCarState *c=&g->m[0].patcar;int s=g->unit_state;
    if((g->flags&0x80000) && g->speed==0.f)return;
    if(g->flags&0x200)g->action=13; /* written to the route task: it persists */
    int a=g->action;
    if(a>=1 && a<=8) { /* 080c7c */
        if(s!=14 && s!=15){g->unit_state=(a&1) ? 14:15;g->flags|=0x800000;}
    } else if(a==9 || a==10) { /* 080cd0 */
        if(s==7 || s==8) {
            g->flags&=~0x800000;g->flags|=0x100000;
            if(g->speed!=0.f){g->speed-=PATCAR_DEC;if(0.f>g->speed){g->speed=0.f;c->coast=0;}}
        } else if(s!=14 && s!=15) {
            g->unit_state=(a&1) ? 14:15;g->flags|=0x810000;c->coast=1;
        }
    } else if(a==11) { /* 080da4; the Benz's 0adf84 leaves 800000 set */
        if(s==15 || s==14) {
            g->unit_state=s==15 ? 12:11;
            if(g->kind!=14)g->flags&=~0x800000;
        }
    } else if(a==12) { /* 080df8: a jump. No route that a script starts asks for it. */
        if(s==3) {
            if(!(g->flags&0x80)){g->unit_state=4;g->vy=.2f;}
        } else if(s==4) {
            if(g->speed>0.f){g->speed-=PATCAR_DEC*3.f;if(0.f>g->speed)g->speed=0.f;}
            else c->coast=0;
        } else {
            g->flags|=0x110000;c->coast=1;
            if(c->airborne>3)g->unit_state=3;
        }
    } else if(a==13 || a==14) { /* 080ee0 / 081014 */
        if(s==2 || (s>=5 && s<=10)) {
            patcar_brake(g);
            if(patcar_rest(g))c->coast=0;
        } else {
            if(a==14)g->unit_state=c->crash_state;
            else if(!(g->flags&0x100000))g->unit_state=2;
            g->flags|=0x110000;c->coast=1;
        }
        if(g->flags&0x200)g->speed=3.f;
    } else if(a==15) { /* 081110 */
        g->flags|=0x10000;
        if(g->speed==0.f){g->flags|=0x80000;c->coast=0;}
        else {c->coast=1;patcar_brake(g);}
    } else if(a==16 && g->kind!=14)g->action=0; /* 081194: one of three samples, then the action is cleared; the Benz table ends at 15 */
}
/* 0bdf30 and 0bdfb0 in hold mode at rate one; 1 when the clip has ended. */
static int patcar_hold(const Gang *g,float *frame,int state)
{
    unsigned frames=route_frames(g,state);float last=frames ? (float)(frames-1):0.f;
    *frame+=1.f;if(*frame>last){*frame=last;return 1;}
    return 0;
}
static int patcar_hold_range(const Gang *g,float *frame,int state,float end)
{
    unsigned frames=route_frames(g,state);float last=frames ? (float)(frames-1):0.f;
    *frame+=1.f;if(*frame>last || *frame>end){*frame=end;return 1;}
    return 0;
}
static void patcar_unit(Gang *g) /* 081454, table 1b8c28; Benz 0aad60, table 1c9a50 */
{
    PatCarState *c=&g->m[0].patcar;GangMember *m=g->m;
    if(g->flags&0x120)return;
    if(g->unit_state!=c->previous_state) {
        c->counter=0;patcar_turn(g,g->action,&c->clip_end);c->previous_state=g->unit_state;
    }
    int s=g->unit_state;
    switch(s) {
    case 0: /* 081700 */
        g->unit_state=1;c->counter=0;c->visual_yaw=c->angles[1];c->loop=0.f;m->frame=0.f;break;
    case 1: /* 08188c */
        if(!(g->flags&1))g->unit_state=13;
        break;
    case 13: /* 0818b4: the idle loop keeps its own clock across states */
        if(!c->counter){m->frame=c->loop;c->counter++;break;}
        c->loop+=1.f;if(c->loop>=(float)route_frames(g,13))c->loop=0.f;
        m->frame=c->loop;c->visual_yaw=c->angles[1];
        break;
    case 14:case 15: /* 082864 / 0829b8: the clip turns the body, the root holds */
        if(!c->counter) {
            m->frame=0.f;c->turn_offset=patcar_turn(g,g->action,&c->clip_end);
            c->turn_action=g->action;c->counter++;break;
        }
        if(patcar_hold_range(g,&m->frame,s,c->clip_end) && c->turn_action==(s==14 ? 9:10))
            g->unit_state=s==14 ? 8:7;
        break;
    case 11:case 12: /* 08265c / 082760 -> 082ba8 */
        if(!c->counter){m->frame=0.f;c->visual_yaw+=c->turn_offset;c->blend=0.f;c->counter++;break;}
        if(patcar_hold(g,&m->frame,s)){g->unit_state=13;c->counter=0;}
        c->visual_yaw=(int)((float)c->visual_yaw+(float)(int16_t)(c->angles[1]-c->visual_yaw)*c->blend);
        if(route_frames(g,s))c->blend+=1.f/(float)route_frames(g,s);
        break;
    case 7:case 8: /* 0820c0 / 082260 */
        if(!c->counter){m->frame=0.f;g->flags|=0x100000;c->visual_yaw+=c->turn_offset;c->counter++;break;}
        if(patcar_hold(g,&m->frame,s))g->flags|=0x80000;
        break;
    case 9:case 10: /* 0823fc / 08252c */
        if(!c->counter) {
            m->frame=0.f;c->visual_yaw+=c->turn_offset;c->turn_offset=0;
            g->flags|=0x100000;c->counter++;break;
        }
        if(patcar_hold(g,&m->frame,s)){g->unit_state=s==9 ? 7:8;c->counter=0;}
        break;
    case 2:case 3:case 4:case 5:case 6: /* 0819d0 and its siblings */
        if(!c->counter){m->frame=0.f;g->flags|=0x100000;c->counter++;break;}
        if(patcar_hold(g,&m->frame,s))g->flags|=0x80000;
        break;
    default:g->flags|=0x80000;break; /* 082b08 */
    }
}

/* The Bike. Clip slots of 1b62bc by state: 2..9 the first eight, the ride
   loop for 0, 1 and 10, then 11..16. */
static void bike_action(Gang *g) /* 083e50, table 1b8ec0, then 083ea8 */
{
    PatCarState *c=&g->m[0].patcar;int s=g->unit_state;
    if(g->flags&0x200)g->action=13;
    int a=g->action;
    if(a>=1 && a<=8) { /* 083f0c */
        if(s!=11 && s!=12){g->flags|=0x800000;g->unit_state=(a&1) ? 11:12;}
    } else if(a==9 || a==10) { /* 083f60 */
        if(s==6 || s==7) {
            g->flags&=~0x800000;g->flags|=0x100000;
            if(g->speed>0.f){g->speed-=PATCAR_DEC;if(0.f>g->speed){g->speed=0.f;c->coast=0;}}
        } else if(s!=11 && s!=12) {
            g->unit_state=(a&1) ? 11:12;g->flags|=0x810000;c->coast=1;
        }
    } else if(a==11) { /* 084030 */
        if(s==12 || s==11){g->flags&=~0x800000;g->unit_state=s==12 ? 9:8;}
    } else if(a==12 || a==13) { /* 084084 / 084144: the stop every started Bike route ends with is 13 */
        if(s==a-10) {
            patcar_brake(g);
            if(patcar_rest(g))c->coast=0;
        } else {
            g->flags|=0x110000;c->coast=1;
            if(a==13)g->speed=3.f;
            g->unit_state=a-10;
        }
    } else if(a==14) { /* 084214 */
        if(s!=14 && s!=15)g->unit_state=14;
    } else if(a==15) { /* 084234 */
        if(s==15)g->unit_state=16;
    } else if(a==16) { /* 08424c */
        g->flags|=0x10000;
        if(g->speed==0.f){g->flags|=0x80000;c->coast=0;}
        else {c->coast=1;g->speed-=PATCAR_DEC;if(0.f>g->speed)g->speed=0.f;}
    } else if(a==17)g->action=0; /* 084394: one of three samples, then the action is cleared */
    else if(a==18) { /* 0842d0 */
        if(s==4 || s==5) {
            patcar_brake(g);
            if(patcar_rest(g))c->coast=0;
        } else {g->flags|=0x110000;c->coast=1;g->unit_state=c->crash_state;}
    }
    s=g->unit_state; /* 083ea8 */
    if(s==10){if(c->airborne>3)g->unit_state=13;}
    else if(s==13 && !(g->flags&0x80))g->unit_state=16;
}
static void bike_blend(int *yaw,int heading,float blend) /* 085848 */
{
    if(fabsf((float)(*yaw-heading))>32768.f)heading+=heading>=0 ? -0x10000:0x10000;
    *yaw=(int)((float)*yaw+(float)(heading-*yaw)*blend);
}
static void bike_unit(Gang *g) /* 084664, table 1b8f30 */
{
    PatCarState *c=&g->m[0].patcar;GangMember *m=g->m;
    if(g->flags&0x120)return;
    if(g->unit_state!=c->previous_state) {
        c->counter=0;patcar_turn(g,g->action,&c->clip_end);c->previous_state=g->unit_state;
    }
    int s=g->unit_state;
    switch(s) {
    case 0: /* 084914 */
        g->unit_state=1;c->counter=0;c->visual_yaw=c->angles[1];c->loop=0.f;m->frame=0.f;break;
    case 1: /* 0849e0 */
        if(!(g->flags&1))g->unit_state=10;
        break;
    case 10: /* 084a08: the ride loop keeps its own clock across states */
        if(!c->counter){m->frame=c->loop;c->counter++;break;}
        c->loop+=1.f;if(c->loop>=(float)route_frames(g,10))c->loop=0.f;
        m->frame=c->loop;c->visual_yaw=c->angles[1];
        break;
    case 11:case 12: /* 0852f0 / 085444: the clip turns the body, the root holds */
        if(!c->counter) {
            m->frame=0.f;c->turn_offset=patcar_turn(g,g->action,&c->clip_end);
            c->turn_action=g->action;c->counter++;break;
        }
        if(patcar_hold_range(g,&m->frame,s,c->clip_end) && c->turn_action==(s==11 ? 9:10))
            g->unit_state=s==11 ? 7:6;
        break;
    case 8:case 9: /* 0850e8 / 0851ec */
        if(!c->counter){m->frame=0.f;c->visual_yaw+=c->turn_offset;c->blend=0.f;c->counter++;break;}
        if(patcar_hold(g,&m->frame,s)){g->unit_state=10;c->counter=0;}
        bike_blend(&c->visual_yaw,c->angles[1],c->blend);
        if(route_frames(g,s))c->blend+=1.f/(float)route_frames(g,s);
        break;
    case 6:case 7: /* 084f08 / 084ff8 */
        if(!c->counter){m->frame=0.f;c->visual_yaw+=c->turn_offset;c->counter++;break;}
        if(patcar_hold(g,&m->frame,s))g->flags|=0x80000;
        break;
    case 2:case 3:case 4:case 5: /* 084b20 and its siblings */
        if(!c->counter){m->frame=0.f;c->counter++;break;}
        if(patcar_hold(g,&m->frame,s))g->flags|=0x80000;
        break;
    case 13: /* 085598: in the air */
        if(!c->counter){m->frame=0.f;c->counter++;break;}
        patcar_hold(g,&m->frame,s);c->visual_yaw=c->angles[1];
        break;
    case 14:case 16: /* 08563c / 085794 */
        if(!c->counter){m->frame=0.f;c->counter++;break;}
        if(patcar_hold(g,&m->frame,s))g->unit_state=s==14 ? 15:10;
        c->visual_yaw=c->angles[1];
        break;
    case 15: /* 0856f0 */
        if(!c->counter){m->frame=0.f;c->counter++;break;}
        m->frame+=1.f;if(m->frame>=(float)route_frames(g,15))m->frame=0.f;
        c->visual_yaw=c->angles[1];
        break;
    default:break;
    }
}

/* 0807e4 / 083c94 / 0ad9c8: an untriggered vehicle has no body, a parked one
   only its solid (the level owns that), every other one the box of 0b6f24. */
static void patcar_register(Gang *g,const float *ppos)
{
    PatCarState *c=&g->m[0].patcar;const RouteBody *b=route_box(g);
    int was=c->body;c->body=0;c->touched=0; /* the source rebuilds its contact list every frame */
    if(g->flags&(1|0x80000))return;
    float sy=heli_sin(c->visual_yaw),cy=heli_cos(c->visual_yaw);
    memcpy(c->previous,c->centre,12);
    c->centre[0]=g->pos[0]+b->z*sy;
    c->centre[1]=g->pos[1]+b->y;
    c->centre[2]=g->pos[2]+b->z*cy;
    if(!was)memcpy(c->previous,c->centre,12);
    c->body=1;
    if(!g->combat || !g->combat->patcar_impact)return;
    float dx=ppos[0]-c->centre[0],dy=ppos[1]-c->centre[1],dz=ppos[2]-c->centre[2];
    const float reach=b->reach+20.f; /* the player's body from its feet */
    if(fabsf(dx)>reach || fabsf(dy)>reach || fabsf(dz)>reach)return;
    float corners[8][3];
    for(int i=0;i<8;i++) { /* authored corner order, as 0b6218's faces expect */
        float x=i&4 ? b->x:-b->x,y=((i+1)&2 ? b->high:b->low)+b->y,z=(i&2 ? b->front:b->back)+b->z;
        corners[i][0]=g->pos[0]+x*cy+z*sy;
        corners[i][1]=g->pos[1]+y;
        corners[i][2]=g->pos[2]-x*sy+z*cy;
    }
    if(g->combat->patcar_impact(g->combat->context,corners,c->centre,c->previous,b->attribute))c->touched=1;
}
static void patcar_spawn(Gang *g)
{
    PatCarState *c=&g->m[0].patcar;
    memset(c,0,sizeof *c);
    c->last_contact=-1;
    if(!(++patcar_serial&65535))patcar_serial++;
    c->serial=(unsigned short)patcar_serial;
    /* 070918 leaves the owner at 0x101; 072b8c runs on the first frame. */
    g->flags=0x101;g->state=0;g->unit_state=0;g->speed=0.f;g->vy=0.f;
}
static void patcar_tick(Gang *g,const float *ppos)
{
    PatCarState *c=&g->m[0].patcar;
    patcar_route(g,ppos);
    if(g->kind==12){bike_action(g);bike_unit(g);}
    else {patcar_action(g);patcar_unit(g);}
    patcar_register(g,ppos);
    float dir[3];patcar_direction(c->angles,dir);memcpy(g->dir,dir,12);
    memcpy(g->m[0].pos,g->pos,12);
    g->m[0].yaw=(float)(int16_t)c->visual_yaw*9.58737992e-5f;
#if JGR_RUNTIME_REPORTS
    if(g->state!=g->log_state) {
        JGR_GAME_TRACE("route%d: state %d->%d pos %.0f,%.0f,%.0f entry %d speed %.3f action %d unit %d flags %x\n",g->kind,g->log_state,g->state,g->pos[0],g->pos[1],g->pos[2],g->wpi,g->speed,g->action,g->unit_state,g->flags);
        g->log_state=g->state;
    }
#endif
}

/* 0b6218 between the boxes registered this tick. Each vehicle keeps its
   nearest partner (a car other than the one it last answered; the Benz has
   no such memory); the crash routine reads it next frame. Footprints are
   compared as rectangles on the ground; vehicles share heights only when
   they overlap vertically. */
static void patcar_footprint(const Gang *g,float axis[2][2],float centre[2])
{
    const PatCarState *c=&g->m[0].patcar;const RouteBody *b=route_box(g);
    float sy=heli_sin(c->visual_yaw),cy=heli_cos(c->visual_yaw);
    const float middle=(b->back+b->front)*.5f+b->z;
    axis[0][0]=cy;axis[0][1]=-sy;axis[1][0]=sy;axis[1][1]=cy;
    centre[0]=g->pos[0]+middle*sy;centre[1]=g->pos[2]+middle*cy;
}
static int patcar_overlap(const Gang *a,const Gang *b) /* two bodies of one shape */
{
    const RouteBody *box=route_box(a);
    const float half[2]={box->x,(box->front-box->back)*.5f};
    if(fabsf(a->pos[1]-b->pos[1])>box->high-box->low)return 0;
    float aa[2][2],ac[2],ba[2][2],bc[2];
    patcar_footprint(a,aa,ac);patcar_footprint(b,ba,bc);
    float d[2]={bc[0]-ac[0],bc[1]-ac[1]};
    for(int k=0;k<4;k++) {
        const float *n=k<2 ? aa[k]:ba[k-2];
        float ra=fabsf(aa[0][0]*n[0]+aa[0][1]*n[1])*half[0]+fabsf(aa[1][0]*n[0]+aa[1][1]*n[1])*half[1];
        float rb=fabsf(ba[0][0]*n[0]+ba[0][1]*n[1])*half[0]+fabsf(ba[1][0]*n[0]+ba[1][1]*n[1])*half[1];
        if(fabsf(d[0]*n[0]+d[1]*n[1])>ra+rb)return 0;
    }
    return 1;
}
static void patcar_contact(Gang *g,const Gang *other,float *best)
{
    PatCarState *c=&g->m[0].patcar;const PatCarState *o=&other->m[0].patcar;
    int attribute=route_box(g)->attribute;
    c->touched=1;
    if(g->kind!=14 && o->serial==c->last_contact)return;
    SourceActorContact r;
    float distance=source_actor_contact(&r,c->centre,c->previous,attribute,o->centre,o->previous,attribute);
    if(c->contact && !(distance<*best))return;
    *best=distance;c->contact=o->serial;
    /* 06de28 with factor one half. */
    float dx=r.center[0]-r.other_center[0],dz=r.center[2]-r.other_center[2];
    if(dx==0.f && dz==0.f) {
        c->push[0]=r.previous[0]-r.center[0];c->push[1]=r.previous[2]-r.center[2];
    } else {
        float inverse=1.f/sqrtf(dx*dx+dz*dz),speed=r.speed*.5f+r.other_speed*.5f;
        c->push[0]=((r.center[0]-r.previous[0])+dx*inverse*speed)*.7f;
        c->push[1]=((r.center[2]-r.previous[2])+dz*inverse*speed)*.7f;
    }
    if(g->kind==12) {
        /* 0844b8: the Bike falls to the side its own movement leaves the
           push on; side holds the crash state itself. */
        c->side=0.f>r.direction[2]*c->push[0]-r.direction[0]*c->push[1] ? 4:5;
        return;
    }
    /* 081220: where the partner is, seen along this car's own movement. */
    float vx=r.other_center[0]-r.center[0],vz=r.other_center[2]-r.center[2];
    float cross[3]={r.direction[1]*vz,r.direction[2]*vx-r.direction[0]*vz,-r.direction[1]*vx};
    float dot=r.direction[0]*vx+r.direction[2]*vz;
    int angle=heli_atan(sqrtf(cross[0]*cross[0]+cross[1]*cross[1]+cross[2]*cross[2]),dot);
    c->side=PATCAR_TURN>angle ? 0:angle>0x7c71 ? 1:0.f>cross[1] ? 3:2;
}
void gang_patcar_contacts(Gang *gangs,int count)
{
    float best[GANG_PATCAR_PAIRS];int car[GANG_PATCAR_PAIRS],cars=0;
    for(int i=0;i<count && cars<GANG_PATCAR_PAIRS;i++) {
        Gang *g=gangs+i;
        if(!g->active || g->mode!=3)continue;
        g->m[0].patcar.contact=0;
        if(g->m[0].patcar.body){best[cars]=0.f;car[cars++]=i;}
    }
    for(int i=0;i<cars;i++)for(int j=i+1;j<cars;j++) {
        Gang *a=gangs+car[i],*b=gangs+car[j];
        const RouteBody *box=route_box(a);
        if(box!=route_box(b))continue;
        const float *p=a->m[0].patcar.centre,*q=b->m[0].patcar.centre;
        const float reach=box->reach*2.f;
        if(fabsf(p[0]-q[0])>reach || fabsf(p[2]-q[2])>reach || fabsf(p[1]-q[1])>reach)continue;
        if(!patcar_overlap(a,b))continue;
        patcar_contact(a,b,best+i);patcar_contact(b,a,best+j);
    }
}
