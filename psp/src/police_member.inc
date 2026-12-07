/* Ordinary Keikan: 076310/077638, state table 1b72d8 and animation
   table 1b7328 (1b7790 and 1b77e0 are the Kidoutai's). World contacts use
   the port's collision adapter; controller distances, turning ramps, grab
   slots and animation clocks are source data. */
static unsigned police_next_token;

#if JGR_PORTABLE_ASSETS
#include "source_data_mixed_police_member_inc__police_clip_frames_0.inc"
#else

#include "generated/source_data/police_member_inc__POLICE_CLIP_FRAMES_0.inc"

#endif

int gang_police_motion(const GangMember *m)
{
    if(m->police.fire) {
        if(m->police.fire==25 && (m->anim==13 || m->anim==19))return 17;
        if(m->police.fire==25 && m->anim==14)return 18;
        if(m->police.fire==25 && m->anim==15)return 3;
        if((m->anim==16 || m->anim==17) && m->police.slot==0)return FIRE_FRONT_GRAB_MOTION;
        int clip=FIRE_MOTION[(unsigned)m->anim<24?m->anim:0];return clip<0?15:clip;
    }
    if(m->police.kairiki) {int clip=KAIRIKI_MOTION[(unsigned)m->anim<22?m->anim:0];return clip<0?10:clip;}
    if(m->police.bomb) {
        if((m->anim==16 || m->anim==17) && m->police.slot==0)return BOMB_FRONT_GRAB_MOTION;
        int clip=BOMB_MOTION[(unsigned)m->anim<22?m->anim:0];return clip<0?0:clip;
    }
    if(m->police.killer) {
        if((m->anim==16 || m->anim==17) && m->police.slot==0)return KILLER_FRONT_GRAB_MOTION;
        return KILLER_MOTION[(unsigned)m->anim<20?m->anim:0];
    }
    if(m->police.riot) {
        int pose=m->secondary_anim>=20 && m->secondary_anim<=22?m->secondary_anim:m->anim;
        if(pose>=20 && pose<=22)return m->speed!=0?RIOT_MOTION[1]:RIOT_MOTION[pose];
        if((m->anim==16 || m->anim==17) && m->police.slot==0)return RIOT_FRONT_GRAB_MOTION;
        return (unsigned)m->anim<23?RIOT_MOTION[m->anim]:RIOT_MOTION[0];
    }
    if(m->police.para) {
        int clip=(unsigned)m->anim<25 ? PARA_MOTION[m->anim]:21;
        if((m->anim==16 || m->anim==17) && m->police.slot==0)clip=27;
        return clip>=0?clip:21;
    }
    if(m->police.dog) {
        static const signed char slots[21]={6,13,-1,-1,7,8,-1,9,13,0,-1,-1,-1,-1,-1,-1,11,11,9,0,10};
        int slot=(unsigned)m->anim<21?slots[m->anim]:6;
        if(m->anim==1 && m->police.blend<=0 && m->speed>1.388888955f)slot=4;
        if((m->anim==16 || m->anim==17) && m->police.slot==0)slot=12;
        return slot>=0?DOG_MOTIONS[slot]:5;
    }
    
#if JGR_PORTABLE_ASSETS
#include "source_data_police_clips.inc"
#else

#include "generated/source_data/police_clips.inc"

#endif

    if(m->anim==16 || m->anim==17)return m->police.slot==0 ? 38:37;
    return (unsigned)m->anim<20 ? clips[m->anim]:27;
}
int gang_police_gait_motion(const GangMember *m)
{return m->police.fire?FIRE_GAIT_MOTION:m->police.kairiki?KAIRIKI_GAIT_MOTION:m->police.bomb?BOMB_GAIT_MOTION:m->police.killer?KILLER_GAIT_MOTION:m->police.riot?RIOT_GAIT_MOTION:m->police.para?PARA_GAIT_MOTION:10;}
static float police_motion_end(const GangMember *m)
{int clip=gang_police_motion(m);return (m->police.fire?FIRE_FRAMES[clip]:m->police.kairiki?KAIRIKI_FRAMES[clip]:m->police.bomb?BOMB_FRAMES[clip]:m->police.killer?KILLER_FRAMES[clip]:POLICE_CLIP_FRAMES[clip])-1.f;}
static int police_bam(float yaw){return (int)lrintf(yaw*10430.378350470453f)&65535;}
static float police_rad(int bam){return (bam&65535)*0.000095873799242853f;}
static int police_approach(int current,int target,int limit)
{int d=(short)(target-current);if(d>limit)d=limit;if(d< -limit)d= -limit;return (current+d)&65535;}
static void police_anim(GangMember *m,int anim)
{
    if(m->anim==anim)return;
    if(m->police.riot && m->anim==1)m->police.walk_frame=m->frame;
    m->police.old_anim=m->anim;m->police.old_motion=gang_police_motion(m);m->police.old_frame=m->frame;
    m->anim=anim;m->frame=anim==18 && !m->police.dog ? 11.f:0.f;
    m->police.blend=(anim==0 || anim==1 || anim==16) ? .8f:0.f;
}
#include "dog_member.inc"

/* 0bdf30 for a clip that repeats; `frames` is the clip's count. */
static void police_clip_loop(float *frame,float step,float frames)
{
    *frame+=step;
    if(*frame>=frames)*frame-=frames;
    if(*frame>=frames)*frame=0.f;
}
/* 0bdf30 for a clip played once: the frame stops on the last one, and the
   call that would pass it answers 1. */
static int police_clip_once(float *frame,float step,float last)
{
    *frame+=step;
    if(*frame>last){*frame=last;return 1;}
    return 0;
}
static void police_animation_tick(GangMember *m,int changed)
{
    if(m->police.dog){dog_animation_tick(m,changed);return;}
    /* 076530 hands a clip that differs from the last one it ran to that
       clip's routine, which only prepares it: the first frame is counted a
       tick later. A clip a routine asks for at its own end is therefore
       prepared one tick after it was asked for. */
    if(changed) {
        /* 076764, 0768e8 and 07720c set their blend up, and 0768e8 enters
           the gait cycle with one source frame. */
        if(m->anim==0 || m->anim==1 || m->anim==16)m->police.blend=.8f;
        if(m->anim==1){m->frame=1.f;m->police.gait=0;}
        return;
    }
    float last=police_motion_end(m);
    switch(m->anim) {
    case 0:
        /* 076764: the pose holds while the blend runs out, and a step that
           moved the member on both axes starts the gait. */
        if(m->police.blend>0.f)m->police.blend=fmaxf(0.f,m->police.blend-.2f);
        else police_clip_loop(&m->frame,1.f,last+1.f);
        if(m->police.moved!=0.f)police_anim(m,1);
        break;
    case 1:
        /* 0768e8: each member owns its gait, even when offscreen. */
        if(m->speed==0.f){police_anim(m,0);break;}
        if(m->police.blend>0.f) {
            m->police.blend=fmaxf(0.f,m->police.blend-.2f);m->police.gait=0;
            police_clip_loop(&m->frame,.7f,last+1.f);
        } else {
            float target=fminf(m->speed/1.388888955f,1.f),d=target-m->police.gait;
            m->police.gait=fabsf(d)<.1f ? target:m->police.gait+(d>0 ? .1f:-.1f);
            police_clip_loop(&m->frame,.7f+.3f*m->police.gait,last+1.f);
        }
        break;
    case 4:police_clip_once(&m->frame,.5f,last);break;
    case 7:case 9:police_clip_once(&m->frame,1.f,last);break;
    case 5:if(police_clip_once(&m->frame,1.f,last))police_anim(m,6);break;
    case 10:case 11:case 18:if(police_clip_once(&m->frame,1.f,last))police_anim(m,12);break;
    case 13:case 14:case 19:if(police_clip_once(&m->frame,1.f,last))police_anim(m,15);break;
    case 12:case 15:if(police_clip_once(&m->frame,1.f,last))police_anim(m,0);break;
    case 16:
        /* 07720c counts the blend down and asks for the held clip once
           nothing is left of it. */
        m->police.blend-=.2f;
        if(!(m->police.blend>0.f)){m->police.blend=0.f;police_anim(m,17);}
        break;
    default:police_clip_loop(&m->frame,1.f,last+1.f);break;
    }
}
/* 074f30: steer toward the formation slot and advance one simulation tick. */
static float police_follow(Gang *g,GangMember *m,const float *target,const float *player)
{
    const float *p=g->par;float dx=target[0]-m->pos[0],dz=target[2]-m->pos[2],d=sqrtf(dx*dx+dz*dz);
    m->flags&=~0x40;
    if(d<p[10]) {
        if(d<m->police.near) {
            m->police.near=p[13];d=fmaxf(d-1.f,0.f);m->speed=fminf(g->speed,d);
            dx=player[0]-m->pos[0];dz=player[2]-m->pos[2];
        } else {
            m->police.near=p[12];
            if(m->speed>g->speed)m->speed=fmaxf(0.f,m->speed-p[7]);
            else if(m->speed==0.f){dx=player[0]-m->pos[0];dz=player[2]-m->pos[2];}
        }
    } else if(!(m->flags&0x80)) {
        m->police.near=p[12];
        float limit=p[g->flags&2 ? 4:3], acceleration=p[6];
        if(d-p[9]>limit+p[5])limit+=p[5];
        /* 075550: withdrawing members run at twice their travel speed. */
        if((m->flags&0x10) && gang_follow_squad(g)) {
            limit=p[3]*2.f;
            acceleration*=4.f;
        }
        if(m->speed<limit)m->speed=fminf(limit,m->speed+acceleration);
        else if(m->speed>limit || !(gang_follow_squad(g) || gang_para_squad(g)))m->speed=fmaxf(0.f,m->speed-p[7]);
    }
    if(d<p[9])m->flags|=0x40;
    int yaw=police_bam(m->yaw),heading=yaw;
    /* 07517a: while the count runs the heading is the facing itself. The port
       makes the wall turn when it queues the stride, so on the stride path
       the first of the sixteen updates takes that turn. */
    if(m->police.turn_wait>0){if(!m->police.stride || m->police.turn_wait==16)heading=m->aim;m->police.turn_wait--;}
    else {
        int wanted=heli_atan(dx,dz)&65535,delta=abs((short)(wanted-yaw));
        if(delta<m->turn_step)m->turn_step=delta;
        else {m->turn_step+= (int)p[22];if(m->turn_step>delta)m->turn_step=delta;if(m->turn_step>(int)p[21])m->turn_step=(int)p[21];}
        heading=police_approach(yaw,wanted,m->turn_step);
    }
    m->aim=heading;float a=police_rad(heading);
    m->pos[0]+=heli_sin(heading)*m->speed;m->pos[2]+=heli_cos(heading)*m->speed;
    m->pos[1]+=m->police.vy;
    /* 0752ca: a standing member faces its heading at once. A moving one keeps
       its facing until 0746f4 has the finished stride. */
    if(!m->police.stride || m->speed==0.f)m->yaw=a;
    return gang_follow_squad(g) ? d-m->speed:d;
}
static void police_release(Gang *g,GangMember *m)
{
    /* 0785a0: offsets at 1b7120, front angle 1b7158; slot ownership is
       retired before falling/getting up. */
    
#if JGR_PORTABLE_ASSETS
#include "source_data_mixed_police_member_inc__off_0.inc"
#else

#include "generated/source_data/police_member_inc__off_0.inc"

#endif

    int front=m->police.slot==0;const float *v=m->police.dog ? DOG_RELEASE+(front?0:3):off[front?0:1];
    float a=m->yaw+police_rad(32768+(front?(m->police.dog?0x111b:0x2239):0)),c=cosf(a),s=sinf(a);
    m->pos[0]+=c*v[0]+s*v[2];m->pos[1]+=v[1];m->pos[2]+=-s*v[0]+c*v[2];
    if(g->combat)police_grip_release(g->combat->grips,m->police.slot,m->police.token);
    m->police.slot=-1;m->state=front?18:17;m->flags=(m->flags|0x1000000)&~0x4000006;
    m->police.vy=.1f;m->visual_yaw=m->yaw;m->speed=0;
}
static int police_try_grab(Gang *g,GangMember *m)
{
    GangCombat *c=g->combat;if(!c || !c->grip_eligible)return 0;
    int slot=police_grip_claim(c->grips,m->police.token);if(slot<0)return 0;
    police_anim(m,16);m->police.slot=slot;m->police.jumps=10;m->police.distance=0;
    m->police.player_state=c->player_state;m->police.vy=m->speed=m->pitch=0.f;m->police.pitch=0;
    m->state=16;m->flags=(m->flags|0x4000000)&~6;
    /* +178 offsets initialize the pending position, not current display
       position. The next state-16 tick blends from the contact position. */
    return 1;
}
static void police_grab_tick(Gang *g,GangMember *m)
{
    GangCombat *c=g->combat;
    if(!c || !police_grip_touch(c->grips,m->police.slot,m->police.token) || !c->grip_anchors_valid) {police_release(g,m);return;}
    int (*obstacle)(void *,const float *,const float *,float *)=m->police.dog?c->dog_obstacle:c->police_obstacle;
    float before[3];memcpy(before,m->pos,12);memcpy(m->pos,c->grip_anchors[m->police.slot],12);
    if(m->anim==16) {for(int j=0;j<3;j++)m->pos[j]=(1.f-m->police.blend)*m->pos[j]+m->police.blend*before[j];return;}
    float d[3];for(int j=0;j<3;j++)d[j]=m->pos[j]-before[j];
    m->police.distance+=sqrtf(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
    if(d[0]!=0 || d[2]!=0)m->yaw=police_rad(police_approach(police_bam(m->yaw),police_bam(atan2f(d[0],d[2])),910));
    if(m->police.player_state!=2 && c->player_state==2)m->police.jumps--;
    m->police.player_state=c->player_state;
    float normal[3];int wall=obstacle && obstacle(c->context,before,m->pos,normal);
    if(m->police.distance>200.f || !c->grip_eligible || (m->flags&0x10) || m->police.jumps<1 || wall)police_release(g,m);
}
static int police_contact_class(const GangMember *m,const SourceActorContact *c)
{
    /* 078f98: two signed dot products, not distance-only grabbing. */
    float d[3],v[3];for(int j=0;j<3;j++){d[j]=c->other_center[j]-m->pos[j];v[j]=c->other_center[j]-c->other_previous[j];}
    float facing=d[0]*sinf(m->yaw)+d[2]*cosf(m->yaw),moving=d[0]*v[0]+d[1]*v[1]+d[2]*v[2];
    return facing<0 ? (moving<0?3:1):(moving<0?0:2);
}
static void police_contact_tick(Gang *g,GangMember *m)
{
    GangCombat *c=g->combat;if(!c || !c->police_contact)return;
    switch(c->player_state){case 6:case 8:case 9:case 10:case 11:return;}
    SourceActorContact hit;if(!c->police_contact(c->context,g,m,&hit))return;
    if(g->flags&1)g->flags|=0x1000;
    int cls=police_contact_class(m,&hit),body;
    switch(hit.other_flags){case 0:case 1:case 2:case 4:case 5:case 6:case 12:case 13:case 15:case 16:body=1;break;default:body=0;}
    if((body && m->speed!=0 && cls!=3) || (!body && cls==2 && m->speed!=0)){police_try_grab(g,m);return;}
    if(g->kind==2 || cls>1 || (body && m->speed!=0))return; /* 078cec/e34: dogs do not stumble */
    /* 06de28 (weight .5): separation plus the recipient's velocity,
       then 078cec/078e34 normalize and choose front/back stumble/fall. */
    float x=hit.center[0]-hit.other_center[0],z=hit.center[2]-hit.other_center[2];
    if(x==0 && z==0)for(int j=0;j<3;j++)m->police.recoil[j]=hit.previous[j]-hit.center[j];
    else {
        float k=(hit.speed*.5f+hit.other_speed*.5f)/sqrtf(x*x+z*z);
        m->police.recoil[0]=((hit.center[0]-hit.previous[0])+x*k)*.7f;
        m->police.recoil[1]=0;
        m->police.recoil[2]=((hit.center[2]-hit.previous[2])+z*k)*.7f;
    }
    float n=0;for(int j=0;j<3;j++)n+=m->police.recoil[j]*m->police.recoil[j];
    if(n>0){n=1.f/sqrtf(n);for(int j=0;j<3;j++)m->police.recoil[j]*=n;}
    int hard=hit.other_speed-hit.speed>=1.85185194f;
    m->speed=hard?1.85185194f:.92592597f;m->police.vy=m->police.recoil[1]*m->speed;
    int turn=police_bam(atan2f(m->police.recoil[0],m->police.recoil[2]));
    m->yaw=police_rad(police_approach(police_bam(m->yaw),turn+(cls==0?32768:0),910));
    m->visual_yaw=m->yaw;
    m->state=cls==0 ? (hard?14:13):(hard?11:10);police_anim(m,m->state);m->flags|=0x1000000;
}
/* 073404..0737b4, Keikan attack record 1b72c4: initial delay 300,
   spacing 120, hold 90, maximum range 200. Group chase is not a command
   for every member to dive; only ready formation members receive bit 2. */
static void riot_unlink(Gang *g);
static void police_attack_tick(Gang *g,float distance,int off_graph,int disabled)
{
    GangCombat *c=g->combat;
    const unsigned *bomb=g->kind==23?BOMB_ATTACK_B:g->kind==5?BOMB_ATTACK_A:NULL;
    switch(g->fire_state) {
    case 0:g->fire_state=1;g->fire_delay=g->kind==2?DOG_ATTACK[2]:g->type==3?KILLER_ATTACK[2]:bomb?bomb[2]:300;g->fire_cursor=0;break;
    case 1:
        if(!(g->flags&2))break;
        /* 073454: the squads of one type (8c2c5848) attack one at a time. A
           squad that finds another of its type with the order set gives its
           own up, and its leader comes round to ask again (071bc8). */
        {const Gang *pool=c ? c->formation_groups:NULL;int taken=0;
         for(int i=0;pool && i<c->formation_group_count && !taken;i++)
             taken=pool+i!=g && pool[i].active && pool[i].mode==0 && pool[i].type==g->type && (pool[i].flags&2);
         if(taken){g->flags&=~2;break;}}
        g->fire_state=2;
        {int ready=0;for(int i=0;i<g->nmem;i++)if(!(g->m[i].flags&0x20))ready|=g->m[i].flags&0x40;
         if(!ready){g->fire_delay=1;g->fire_cursor=g->nmem;}
         else {
             if(g->flags&0x800)g->fire_delay=1;
             if(g->kind==2 && c && c->sound)c->sound(c->context,(int)0xffff0007u,g->pos);
         }}
        break;
    case 2:
        if(distance>200 || off_graph || disabled || (g->flags&0x4000))g->fire_cursor=g->nmem;
        else if(!(g->flags&0x10) && --g->fire_delay<1) {
            g->fire_delay=(g->flags&0x800)?1:(g->kind==2?DOG_ATTACK[0]:g->type==3?KILLER_ATTACK[0]:bomb?bomb[0]:120);
            while(g->fire_cursor<g->nmem) {
                GangMember *m=g->m+g->fire_cursor++;
                if(!(m->flags&0x40) || (m->flags&0x20))continue;
                m->flags|=2;
                if(c && c->police_aim)c->police_aim(c->context,(int)g->par[20],m->police.recoil);
                else memcpy(m->police.recoil,g->target,12);
                break;
            }
        }
        if((g->flags&0x10) || g->fire_cursor>=g->nmem) {
            g->flags|=8;g->speed=0;g->fire_state=3;g->fire_delay=0;
            /* 073646: with its last member sent, the squad lets the one that
               followed it go; that one makes for the player by itself again. */
            if(g->formation_next)riot_unlink(g->formation_next);
        }
        break;
    case 3:{
        if(g->fire_delay==0 && !(g->flags&0x10)) {
            int active=0;for(int i=0;i<g->nmem;i++)if(!(g->m[i].flags&0x20))active|=g->m[i].flags&2;
            if(!active){g->fire_state=0;g->flags&=~10;}
        }
        if(++g->fire_delay>(g->kind==2?DOG_ATTACK[1]:g->type==3?KILLER_ATTACK[1]:bomb?bomb[1]:90) || (g->flags&0x10)) {
            for(int i=0;i<g->nmem;i++) {
                GangMember *m=g->m+i;
                if(m->flags&2){m->flags|=0x80000000u;m->flags&=~2;}
                m->flags&=~4;
            }
            g->fire_state=4;g->fire_delay=0;
        }
        break;}
    case 4:{
        int active=0;if(g->fire_delay++<300)for(int i=0;i<g->nmem;i++)if(!(g->m[i].flags&0x20))active|=g->m[i].flags&0x80000000u;
        if(!active){g->fire_state=0;g->flags&=~14;}
        break;}
    }
}
#include "para_member.inc"
#include "riot_member.inc"
#include "burning_member.inc"

/* 0746f4 hands a stride that found a floor to 06da4c: the facing (+0x7c)
   takes the stride's angle once it measures 0.1 on either axis, and a
   shorter stride leaves it. */
static int police_stride_facing(const float from[3],const float to[3],int floor,int *facing)
{
    float dx=to[0]-from[0],dz=to[2]-from[2];
    if(!floor || (fabsf(dx)<.1f && fabsf(dz)<.1f))return 0;
    *facing=heli_atan(dx,dz)&65535;return 1;
}
/* 0749c4 registers the segment from the displayed feet to the proposed
   step. 0746f4 consumes its first intersection before the next AI update. */
static void police_queue_stride(Gang *g,GangMember *m,const float before[3])
{
    m->flags&=~0x200;
    if(m->police.grounded && !(m->flags&0x80) && !memcmp(before,m->pos,12))return;
    RivalTerrain h;
    g->combat->police_terrain(g->combat->context,before,m->pos,m->flags,&h);
    if(h.hit) {
        m->pos[0]=h.point[0];
        m->pos[2]=h.point[2];
        if(h.wall) {
            for(int j=0;j<3;j++)m->pos[j]+=h.normal[j];
            /* 074f30 turns along the wall after 0746f4 has set the facing. */
            int facing=police_bam(m->yaw);police_stride_facing(before,m->pos,h.floor,&facing);
            memcpy(m->dive.wall_normal,h.normal,sizeof m->dive.wall_normal);
            m->flags|=0x200;
            /* Only a member whose next update follows (074f30) reads the wall. */
            int follows=m->police.riot ? (m->state>=3 && m->state<=5) || m->state==8 || m->state==9
                       :m->state==3 || m->state==4 || m->state==8 || m->state==9 ||
                        (m->police.para && (m->state==19 || m->state==20));
            if(follows && !m->police.turn_wait) {
                float dx=m->pos[0]-m->police.last_wall[0];
                float dy=m->pos[1]-m->police.last_wall[1];
                float dz=m->pos[2]-m->police.last_wall[2];
                int alternate=dx*dx+dy*dy+dz*dz<=4.f;
                int angles[3]={0,facing,0};
                solo_wall_turn(angles,h.normal,alternate?m->police.wall_choice:1);
                if(alternate)m->police.wall_choice^=1;
                memcpy(m->police.last_wall,m->pos,sizeof m->pos);
                m->aim=angles[1];
                m->police.turn_wait=16; /* first turn, then 15 held updates */
            }
        }
    }
    m->police.grounded=h.floor;
    if(h.floor) {
        m->pos[1]=h.height;
        m->police.vy=m->pos[1]-before[1];
        m->flags&=~0x80;
    } else {
        m->police.vy=fmaxf(-g->par[18],fminf(0.f,m->police.vy)-g->par[17]);
        m->flags|=0x80;
    }
    memcpy(m->police.next_feet,m->pos,sizeof m->pos);
    memcpy(m->pos,before,sizeof m->pos);
    g->pending_strides|=1u<<(m-g->m);
}

static void police_publish_strides(Gang *g)
{
    unsigned pending=g->pending_strides;
    for(int i=0;pending;pending>>=1,i++)if(pending&1u) {
        GangMember *m=&g->m[i];int facing;
        if(police_stride_facing(m->pos,m->police.next_feet,m->police.grounded,&facing))m->yaw=police_rad(facing);
        /* 0746f4 turns the member to a step that ends on a floor in pitch as
           well (06da4c with the whole turn allowed, which leaves a step short
           of 0.1 on both axes alone); a step that ends in the air levels it. */
        if(!m->police.grounded)m->police.pitch=0;
        else {
            float v[3]={m->police.next_feet[0]-m->pos[0],m->police.next_feet[1]-m->pos[1],m->police.next_feet[2]-m->pos[2]};
            int a[3]={m->police.pitch,0,0};
            heli_vector_angles(v,a);m->police.pitch=a[0];
        }
        m->police.moved=(m->police.next_feet[0]-m->pos[0])*(m->police.next_feet[2]-m->pos[2]);
        memcpy(m->pos,m->police.next_feet,sizeof m->pos);
    }
    g->pending_strides=0;
}

/* 075328 keeps the ballistic velocity separate from the feet's terrain
   velocity. A wall hit stops forward travel and pushes the next step out. */
static void police_dive_step(Gang *g,GangMember *m,int pursuit)
{
    float *vy=pursuit?&m->dive.vy:&m->police.vy;
    if(pursuit && (m->flags&0x200)) {
        for(int j=0;j<3;j++)m->pos[j]+=3.f*m->dive.wall_normal[j];
        m->speed=0.f;
    }
    /* The step runs along the member's own forward (104300), pitch
       included: a leap that starts on the step up a kerb covers less ground
       on its first update. The height comes from the fall alone. */
    float level=pursuit && m->police.pitch?heli_cos(m->police.pitch):1.f;
    m->pos[0]+=sinf(m->yaw)*level*m->speed;m->pos[2]+=cosf(m->yaw)*level*m->speed;
    m->pos[1]+=*vy;
    *vy=fmaxf(-g->par[18],*vy-g->par[17]);
}

static void police_member_tick(Gang *g,GangMember *m,const float *player,float (*ground)(void *,float,float,float),void *ctx)
{
    if(m->flags&0x20)return;
    if(m->police.riot && m->state<10)m->visual_yaw=m->yaw; /* a knock-back or a hold keeps its own facing (+0xec) */
    int (*obstacle)(void *,const float *,const float *,float *)=g->combat?(m->police.dog?g->combat->dog_obstacle:g->combat->police_obstacle):NULL;
    int old_anim=m->anim;float old[3];memcpy(old,m->pos,12);
    /* The contacts a state routine reads were found after the last update,
       from the bodies as registered then: one published step behind. */
    memcpy(m->police.body,m->police.token?m->police.previous:old,12);
    memcpy(m->police.previous,old,12);
    if(!m->police.token){if(++police_next_token==0)++police_next_token;m->police.token=police_next_token;m->police.slot=-1;m->police.near=g->par[12];m->police.grounded=!m->police.para;}
    if((g->kind==2 || g->kind==4 || m->police.fire || m->police.kairiki) && !(g->flags&0x100))m->flags&=~0x100;
    if(!(g->flags&1))m->flags&=~1;
    if(g->flags&0x10)m->flags|=0x10;
    if(g->kind!=2 && (g->flags&0x10000) && m->state==3){m->state=9;police_anim(m,m->speed?1:2);}
    /* 0946d0 / 071260 rotate the authored formation by owner yaw plus
       0x8000, both at creation and for subsequent pursuit targets (0713b0).
       The trooper tables are stored already turned. */
    float sign=m->police.para?1.f:-1.f;
    float target[3]={g->pos[0]+sign*(m->off[0]*g->dir[2]+m->off[2]*g->dir[0]),g->pos[1],g->pos[2]+sign*(-m->off[0]*g->dir[0]+m->off[2]*g->dir[2])};
    /* 0746f4 keeps the authored spawn height while a grounded member has
       zero speed and vertical velocity. Placing the slot is not a stride. */
    int stationary_setup=m->state<=2 && gang_follow_squad(g) && !m->police.para &&
                         !(m->flags&0x80) && m->speed==0.f && m->police.vy==0.f;
    /* 077638 ends every update in 0749c4 (the dogs' own 094ba8 calls it as
       well), so a step is a stride whatever the state: the walk, a knock-back,
       the fall from a hold. A member who lies answers with four probes instead
       (074c44) and keeps his place. A parachute member's task has no stride
       routine of its own either (07c5b0 clears +250); its descent keeps the
       landing path below. */
    int stride_state=m->police.para ? (m->state==3 || m->state==4 || m->state==5 || m->state==8 || m->state==9 ||
                                       m->state==19 || m->state==20)
                    :m->police.dog ? m->state>=1
                    :(m->state>=3 && m->state!=6 && m->state!=7);
    int stride_terrain=(gang_follow_squad(g) || gang_para_squad(g)) && g->combat && g->combat->police_terrain && stride_state;
    m->police.stride=stride_terrain;
    int private_done=0;
    if(m->police.fire)private_done=fire_private_tick(g,m,target,player);
    else if(m->police.kairiki)private_done=kairiki_private_tick(g,m,target,player);
    else if(m->police.para)private_done=para_private_tick(g,m,target,player);
    else if(m->police.riot)private_done=riot_private_tick(g,m,target,player);
    else if(m->police.bomb) {
        if(m->state==19)private_done=1;
        else if(m->state==20) {
            police_contact_tick(g,m);
            if(!(m->flags&0x2000)){m->state=3;police_anim(m,0);}
            private_done=1;
        }
    }
    if(!private_done)switch(m->state) {
    case 0:
        m->state=1;m->anim=8;m->frame=0;memcpy(m->pos,target,12);
        if(g->kind==2) {
            memcpy(m->police.pace_origin,m->pos,12);m->police.pace_yaw=police_bam(atan2f(g->dir[0],g->dir[2]));
            m->police.head=16384;m->yaw=police_rad(m->police.pace_yaw+16384);m->speed=.648148179f;
        }
        break;
    case 1:
        if(m->flags&0x10){m->state=3;police_anim(m,1);}
        else if(!(m->flags&1)){m->state=2;police_anim(m,9);}
        else if(g->kind==2)dog_pace(m,g->par);else police_contact_tick(g,m);
        break;
    case 2:if(m->frame>=(g->kind==2?17.f:g->kind==4?28.f:(m->police.killer || m->police.bomb || m->police.kairiki)?police_motion_end(m):20.f)){m->state=3;m->flags&=~0x100;police_anim(m,0);}break;
    case 3:
        police_follow(g,m,target,player);
        if(m->speed==0 && m->police.vy==0){if(++m->timer>30){m->flags|=0x80;m->timer=0;}}else m->timer=0;
        if(m->flags&2){m->state=4;m->flags&=~0x8000000;}
        else if(m->police.bomb && (m->flags&0x2000)){m->state=20;police_anim(m,21);m->flags&=~0x8000000;m->speed=0;}
        else {
            police_contact_tick(g,m);
            /* 077be8 marks a member within 20 of the player and keeps the
               mark out to 25, whatever the family. */
            float x=player[0]-m->pos[0],y=player[1]-m->pos[1],z=player[2]-m->pos[2],d=x*x+y*y+z*z;
            if(d<400.f || ((m->flags&0x8000000) && d<625.f))m->flags|=0x8000000;else m->flags&=~0x8000000;
        }
        break;
    case 4:{
        int pursuit=gang_police_pursuit(g);
        int scatter=(g->flags&0x800) && (pursuit || g->kind==2);
        float x=m->police.recoil[0],z=m->police.recoil[2];
        if(scatter) {
            GangCombat *c=g->combat;
            unsigned rx=c && c->random15 ? c->random15(c->context):16384;
            unsigned rz=c && c->random15 ? c->random15(c->context):16384;
            x+=rx*(40.f/32768.f)-20.f;
            z+=rz*(40.f/32768.f)-20.f;
        }
        x-=m->pos[0];z-=m->pos[2];
        /* 0755b8: the head-on attack covers the distance to its scattered
           target in the usual flight time and allows a smaller turn. */
        float distance=scatter ? sqrtf(x*x+z*z):g->par[19];
        m->speed=distance/g->par[20];
        if(pursuit) {
            if(fabsf(x)>=.1f || fabsf(z)>=.1f) {
                int turn=scatter ? 0x71c:0x2aaa;
                m->yaw=police_rad(heli_turn(police_bam(m->yaw),heli_atan(x,z),turn));
                m->police.pitch=heli_turn(m->police.pitch,0,turn); /* the target is taken level with the feet */
            }
        } else m->yaw=police_rad(police_approach(police_bam(m->yaw),police_bam(atan2f(x,z)),0x2aaa));
        float lift=g->par[17]*g->par[20]*.5f;
        if(pursuit)m->dive.vy=m->police.vy+lift;
        else m->police.vy=(g->kind==2?m->police.vy:0.f)+lift;
        m->flags|=0x82;m->police.grounded=0;m->state=5;police_anim(m,4);
        if(g->kind!=23 && g->combat && g->combat->sound)g->combat->sound(g->combat->context,g->kind==2?(int)0xffff000bu:m->police.killer?0x30003:m->police.bomb?(g->kind==5?0x50001:-1):4,m->pos);
        /* 077cdc advances the launch. Contact starts with the next update. */
        if(pursuit){police_dive_step(g,m,1);break;}
    }
        /* 077cdc advances 075328 on the entry tick too. */
        /* fall through */
    case 5:{
        int pursuit=gang_police_pursuit(g);
        /* 077d4c / 07c03c test contact and blast radius at the displayed
           feet, while 075328 writes a separate proposed position. */
        if(!pursuit)police_dive_step(g,m,0);
        SourceActorContact contact;
        if((!pursuit || !(m->flags&4)) && g->combat && g->combat->police_contact &&
           g->combat->police_contact(g->combat->context,g,m,&contact))m->flags|=4;
        if(m->police.bomb && g->kind==5) {
            if(m->police.grounded) {
                float x=player[0]-m->pos[0],y=player[1]-m->pos[1],z=player[2]-m->pos[2];
                if((m->flags&4) || x*x+y*y+z*z<=225.f) {
                    m->state=19;police_anim(m,20);m->speed=0;m->police.vy=0;
                    if(g->combat && g->combat->explosion)g->combat->explosion(g->combat->context,m->pos,0);
                    break;
                }
            }
        } else if((m->flags&4) && police_try_grab(g,m))break;
        if(m->police.grounded){m->state=g->kind==2?19:6;police_anim(m,5);m->speed=0;m->police.pitch=0;if(pursuit)m->police.vy=0.f;if(g->kind!=2)m->flags|=0x2000000;
            if(g->kind!=23 && g->combat && g->combat->sound)g->combat->sound(g->combat->context,g->kind==2?(int)0xffff000bu:m->police.killer?0x30009:m->police.bomb?(g->kind==5?0x50002:-1):13,m->pos);}
        else if(pursuit)police_dive_step(g,m,1);
        break;}
    case 6:m->pos[1]+=m->police.vy;if(m->flags&0x80000000u){m->state=7;police_anim(m,7);}break;
    case 7:{
        /* 077e58: a member who is not called off stays down, in the lying
           clip, while the player's body is on the panel over his back
           (07552c). Otherwise he gets up, and the state ends on the last
           frame of the clip in hand. */
        GangCombat *c=g->combat;
        int last=m->frame>=police_motion_end(m);
        if(!(m->flags&0x10) && c && c->police_trodden && c->police_trodden(c->context,g,m)){police_anim(m,6);m->flags|=0x2000000;break;}
        police_anim(m,7);m->flags=(m->flags|0x1000000)&~0x2000000u;
        if(last){m->state=8;m->timer=0;m->flags&=~0x3000082;police_anim(m,1);}
        break;}
    case 8:if(police_follow(g,m,target,player)<=g->par[10] || ++m->timer>300){m->state=3;m->flags&=~0x80000002;m->timer=0;}break;
    case 9:if(m->speed!=0)police_follow(g,m,target,player);m->speed=fmaxf(0,m->speed-g->par[7]);
        if(!(g->flags&0x10000) || (m->flags&0x10)){m->state=3;police_anim(m,0);}else if(!m->police.kairiki)police_contact_tick(g,m);break;
    case 10:case 11:case 13:case 14:
        if(!m->police.stride) {
            for(int j=0;j<3;j++)m->pos[j]+=m->police.recoil[j]*m->speed;
            m->speed=fmaxf(0,m->speed-.09259259f);
            if(m->anim==12)m->state=12;else if(m->anim==15)m->state=15;break;
        }
        /* 078020..0783ec: while the push lasts the member slides along it,
           his height following +0xf0, and turns to it by 0x38e an update:
           his face when he was struck from behind (10, 11), his back when
           from the front (13, 14). The update that finds the clip over
           drops its step. */
        if(m->speed!=0.f) {
            const float *push=m->police.recoil;
            m->pos[0]+=push[0]*m->speed;m->pos[1]+=m->police.vy;m->pos[2]+=push[2]*m->speed;
            if(fabsf(push[0])>=.1f || fabsf(push[2])>=.1f) {
                int back=m->state>=13 ? 32768:0;
                int facing=police_approach(police_bam(m->visual_yaw)+back,heli_atan(push[0],push[2])&65535,910);
                m->yaw=m->visual_yaw=police_rad((facing-back)&65535);
            } else m->yaw=m->visual_yaw;
            m->speed=fmaxf(0,m->speed-.09259259f);
        }
        if(m->anim==12 || m->anim==15){m->state=m->anim;m->speed=0;m->flags&=~0x4000000;memcpy(m->pos,old,12);}
        break;
    case 12:case 15:
        m->pos[1]+=m->police.vy;
        if(m->anim==0) {
            /* 078238, 07850c: a member who was waiting goes back to it, and
               one whose squad regroups joins that. */
            m->flags&=~0x1000000;m->speed=0;
            if(m->police.stride && (m->flags&1)){m->state=1;police_anim(m,8);}
            else if(m->police.stride && (g->flags&0x10000)){m->state=9;police_anim(m,2);}
            else m->state=3;
        }
        break;
    case 16:police_grab_tick(g,m);break;
    case 19: /* Dog 094ff0: land, then watch or get up. */
        if(m->frame==DOG_CLIP_FRAMES[gang_police_motion(m)]-1.f) {
            if(m->flags&4){m->state=20;police_anim(m,20);}
            else {m->state=21;police_anim(m,7);m->flags&=~2;}
        }
        /* 094ff0 turns the dog to the facing its last hold left in +0xec:
           zero for a dog that has not held the player yet. */
        m->police.vy=.01f;m->yaw=m->visual_yaw;break;
    case 20:
        if(m->flags&0x80000000u){m->state=21;police_anim(m,7);}m->police.vy=.01f;break;
    case 21:
        m->flags&=~0x3000000;
        if(m->frame==DOG_CLIP_FRAMES[gang_police_motion(m)]-1.f){m->state=8;police_anim(m,1);m->timer=0;}
        m->police.vy=.01f;break;
    case 17:
        if(g->kind==2){dog_release_fall(m,18);break;}
        m->pos[1]+=m->police.vy;m->yaw=m->visual_yaw;
        if(m->anim==16 || m->anim==17)police_anim(m,18);else if(m->anim!=18)m->state=12;break;
    case 18:
        if(g->kind==2){dog_release_fall(m,19);break;}
        m->pos[1]+=m->police.vy;
        if(m->anim==16 || m->anim==17){police_anim(m,19);m->yaw+=police_rad(0x2239);}else if(m->anim!=19){m->state=15;m->yaw=m->visual_yaw;}break;
    }
    if(!(m->police.bomb && m->anim==20) && m->state!=16 && !(m->police.para && (m->flags&0x100))) {
        if(m->police.slot>=0){if(g->combat)police_grip_release(g->combat->grips,m->police.slot,m->police.token);m->police.slot=-1;}
        if(stride_terrain)police_queue_stride(g,m,old);
        else if(!stationary_setup) {
            if(obstacle && m->speed!=0) {
                float normal[3];if(obstacle(g->combat->context,old,m->pos,normal)) {
                    m->pos[0]=old[0];m->pos[2]=old[2];m->flags|=0x200;
                    float d=sinf(m->yaw)*normal[2]-cosf(m->yaw)*normal[0];
                    m->aim=police_bam(atan2f(d<0?-normal[2]:normal[2],d<0?normal[0]:-normal[0]));m->police.turn_wait=15;
                    if(m->state==5)m->speed=0;
                }
            }
            int moved=memcmp(old,m->pos,12)!=0;
            if((g->combat && g->combat->police_floor) || ground) {
                if(moved || !m->police.grounded || (m->flags&0x80)) {
                    float y=0;int hit;
                    if(g->combat && g->combat->police_floor)
                        hit=g->combat->police_floor(g->combat->context,old,m->pos,m->flags,&y);
                    else {y=ground(ctx,m->pos[0],fmaxf(old[1],m->pos[1]),m->pos[2]);hit=m->pos[1]<=y;}
                    if(hit && m->police.vy<=0){m->pos[1]=y;m->police.vy=0;m->police.grounded=1;m->flags&=~0x80;}
                    else {m->police.grounded=0;m->flags|=0x80;if(m->state!=5)m->police.vy=fmaxf(-g->par[18],m->police.vy-g->par[17]);}
                }
            }
        }
    }
    /* 076764 starts the gait on a step that moved the member on both axes
       (+0x6c against +0xe0). A stride is measured when it is published. */
    if(!m->police.stride)m->police.moved=(m->pos[0]-old[0])*(m->pos[2]-old[2]);
    /* 077638 follows +260 (Fire's voice) until completion, independently of
       the animation gate. The sound task recalculates listener falloff in
       0e6ee0. */
    if(m->police.fire && m->gun.audio_token && g->combat && g->combat->voice_sound)
        m->gun.audio_token=g->combat->voice_sound(g->combat->context,m->gun.audio_token,-1,m->pos);
    if(m->police.fire || m->police.kairiki) {
        if(!(m->flags&0x120)) {
            int current=m->anim;
            if(m->police.fire)fire_animation_tick(g,m,m->secondary_anim!=current);
            else kairiki_animation_tick(g,m,m->secondary_anim!=current);
            m->secondary_anim=current;
        }
    } else if(m->police.riot) {
        if(!(m->flags&0x120)) {
            int current=m->anim;riot_animation_tick(g,m,m->secondary_anim!=current);m->secondary_anim=current;
        }
    } else if(m->police.para) {
        /* 077638 dispatches the main state before 076530's animation. */
        if(!(m->flags&0x120)) {
            int current=m->anim;
            para_animation_tick(m,m->secondary_anim!=current);m->secondary_anim=current;
        }
        /* 077638 follows +264 (the burst's loop) until completion, whatever
           the animation gate. It does so at the top of the update and the
           firing clip (07cef4) stops the sound at once; here the follow comes
           after the animation, so a sound let go there is not offered on this
           update and stops at its end. A burst's start makes its own check
           (para_private_tick). */
        if(m->gun.audio_token && g->combat && g->combat->voice_sound)
            m->gun.audio_token=g->combat->voice_sound(g->combat->context,m->gun.audio_token,-1,m->pos);
    } else if(m->police.bomb && m->anim==20) {
        if(old_anim==20 && ++m->frame>=BOMB_BLAST_FRAMES-1.f) {
            m->flags|=0x20;int live=0;
            for(int i=0;i<g->nmem;i++)live|=!(g->m[i].flags&0x20);
            if(!live)g->flags|=0x20;
        }
    } else {
        /* 076530 leaves a held or removed member alone and compares the clip
           with the last one it ran (+0x208), so a clip a routine asks for at
           its end is seen a tick later. */
        if(!(m->flags&0x120)) {
            int current=m->anim;
            police_animation_tick(m,m->secondary_anim!=current);m->secondary_anim=current;
        }
    }
    m->police.moved=0.f;
    if(g->kind==23 && !(m->flags&0x120) && m->anim!=20) {
        GangCombat *c=g->combat;
        enemy_hand_flames_tick(&m->police.flames,c?c->random15:NULL,c?c->context:NULL);
        if(m->police.flames.ready==2 && c && c->burning_hands)c->burning_hands(c->context,g,m);
    }
}
/* 0757cc is part of 077638: the Keikan, their dogs, the Kidoutai, the suited
   agents, Kairiki, the flame and the parachute troops. It reads the contacts
   of the body 0749c4 registered, whoever the other member belongs to. The
   Bomb troopers' own routine (07bb..) never calls it. */
static int police_crowd_family(const Gang *g)
{
    return g->mode==0 && (g->kind==0 || g->kind==2 || g->kind==3 || g->kind==4 || g->kind==6 ||
                          g->kind==9 || g->kind==25 || g->type==7);
}
static int police_crowd_group(const Gang *g)
{
    return g->active && !(g->flags&0x20) && police_crowd_family(g) && g->nmem>0;
}

/* 0749c4 only registers an ordinary body within 50 units of the player.
   A hidden, retired, attached or recovering member supplies no peer contact. */
static void police_crowd_bounds(Gang *g,const float player[3])
{
    unsigned members=0;
    for(int i=0;i<g->nmem;i++) {
        const GangMember *m=&g->m[i];
        if(m->flags&0x07000120)continue;
        /* 074a9c: with the order in hand a member registers its second body
           (1b6fa4), the same capsule without the squad bodies' class bit. It
           neither pushes a squad-mate nor is pushed until the order is over. */
        if((m->flags&2) && g->kind!=2 && !m->police.para)continue;
        float x=m->pos[0],z=m->pos[2];
        float dx=x-player[0],dy=m->pos[1]-player[1],dz=z-player[2];
        if(dx*dx+dy*dy+dz*dz>=2500.f)continue;
        if(!members) {
            g->crowd_min_x=g->crowd_max_x=x;
            g->crowd_min_z=g->crowd_max_z=z;
        } else {
            if(x<g->crowd_min_x)g->crowd_min_x=x;
            if(x>g->crowd_max_x)g->crowd_max_x=x;
            if(z<g->crowd_min_z)g->crowd_min_z=z;
            if(z>g->crowd_max_z)g->crowd_max_z=z;
        }
        members|=1u<<i;
    }
    g->crowd_members=members;
}

void gang_crowd_begin(GangCombat *combat,Gang *groups,int count,const float player[3])
{
    combat->formation_groups=groups;
    combat->formation_group_count=count;
    Gang *first=NULL;
    for(int i=count-1;i>=0;i--) {
        Gang *g=&groups[i];
        if(g->pending_strides)police_publish_strides(g);
        if(!police_crowd_group(g))continue;
        g->crowd_next=first;
        first=g;
    }
    combat->crowd_first=first && first->crowd_next ? first:NULL;
    for(Gang *g=combat->crowd_first;g;g=g->crowd_next)police_crowd_bounds(g,player);
}

/* 0757cc: move the recipient by half of the remaining four-unit overlap. */
static int police_separate_pair(GangMember *a,const GangMember *b,int skip_vertical)
{
    float x=a->pos[0]-b->pos[0],z=a->pos[2]-b->pos[2];
    if(fabsf(x)>=4.f || fabsf(z)>=4.f || (skip_vertical && x==0.f && z==0.f))return 0;
    float y=a->pos[1]-b->pos[1];
    float squared=x*x+y*y+z*z;
    if(!(squared>0.f && squared<16.f))return 0;
    float distance=sqrtf(squared),scale=(4.f-distance)*.5f/distance;
    a->pos[0]+=x*scale;
    a->pos[1]+=y*scale;
    a->pos[2]+=z*scale;
    return 1;
}

static void police_separate(Gang *g,const float player[3])
{
    if(g->kind==5 || g->kind==23)return;
    /* 0757cc skips coincident XZ roots. Other formations retain their
       existing vertical spacing when falling or landing on a squadmate. */
    int skip_vertical=police_crowd_family(g);
    unsigned registered=~0u;
    if(skip_vertical) {
        /* 0749c4 registers the body for any peer contact, including peers
           in this formation. Multi-squad bounds already contain this mask. */
        if(!g->combat || !g->combat->crowd_first) {
            if(g->nmem<2)return;
            police_crowd_bounds(g,player);
        }
        registered=g->crowd_members;
        if(!registered)return;
    }
    unsigned pending=0;
    for(int i=0;i<g->nmem;i++) {
        GangMember *a=&g->m[i];
        /* A trooper's descent and landing are its states 19 and 20. */
        int placed=(a->state>=3 && a->state<10) || (a->police.para && (a->state==19 || a->state==20));
        if(!(registered&(1u<<i)) || !placed || (a->flags&0x20))continue;
        int j;
        for(j=0;j<g->nmem;j++) {
            const GangMember *b=&g->m[j];
            if(i!=j && (registered&(1u<<j)) && !(b->flags&0x20) && police_separate_pair(a,b,skip_vertical))break;
        }
        if(j==g->nmem)pending|=1u<<i;
    }

    if(!pending || !g->combat || !g->combat->crowd_first || !police_crowd_group(g))return;
    pending&=g->crowd_members;
    for(const Gang *other=g->combat->crowd_first;other && pending;other=other->crowd_next) {
        if(other==g || !other->active || (other->flags&0x20) || !other->crowd_members ||
           other->crowd_min_x-g->crowd_max_x>=4.f || g->crowd_min_x-other->crowd_max_x>=4.f ||
           other->crowd_min_z-g->crowd_max_z>=4.f || g->crowd_min_z-other->crowd_max_z>=4.f)continue;
        for(int i=0;i<g->nmem;i++) {
            if(!(pending&(1u<<i)))continue;
            for(int j=0;j<other->nmem;j++) {
                if((other->crowd_members&(1u<<j)) && police_separate_pair(&g->m[i],&other->m[j],1)) {
                    pending&=~(1u<<i);
                    break;
                }
            }
        }
    }
}
