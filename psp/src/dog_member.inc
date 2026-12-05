/* Dog-private state/animation handlers 093fdc..09521c. Common pursuit,
   leap launch, body contact and grip ownership are shared in the original. */
float gang_dog_turn_frame(const GangMember *m)
{
    int head=m->police.head;
    return head>0 ? 9.f*(16384-head)/16384.f : 19.f-(head+16384)*10.f/16384.f;
}
static void police_clip_loop(float *frame,float step,float frames);
static int police_clip_once(float *frame,float step,float last);
/* The dog's clip routines, 1ba1a0. 076530 hands a clip that differs from the
   last one it ran to its routine, which only prepares it. */
static void dog_animation_tick(GangMember *m,int changed)
{
    if(changed) {
        /* 093fdc, 09411c and 0944dc set their blend up. 09411c counts its
           first frame on a clock of its own (+0x20c): the walk shown starts
           at frame zero. */
        if(m->anim==0 || m->anim==1 || m->anim==16)m->police.blend=.8f;
        return;
    }
    float frames=DOG_CLIP_FRAMES[gang_police_motion(m)];
    /* +0xec, the facing a hold or a recoil leaves behind, is zero until the
       first one: a dog that has not held the player yet stands still only
       when it happens to face that way. */
    int settled=police_bam(m->visual_yaw)==police_bam(m->yaw);
    switch(m->anim) {
    case 0:
        /* 093fdc: the pose holds while the blend runs out. */
        if(m->police.blend>0.f)m->police.blend=fmaxf(0.f,m->police.blend-.2f);
        else police_clip_loop(&m->frame,1.f,frames);
        if(m->police.moved!=0.f || !settled)police_anim(m,1);
        break;
    case 1:
        /* 09411c: the run takes over from the walk above 1.3889 once the
           blend is out; gang_police_motion picks it. */
        if(m->speed==0.f && settled){police_anim(m,0);break;}
        if(m->police.blend>0.f)m->police.blend=fmaxf(0.f,m->police.blend-.2f);
        police_clip_loop(&m->frame,1.f,frames);
        break;
    case 4:police_clip_once(&m->frame,14.f/21.f,frames-1.f);break; /* 0942a0: the clip's length over the flight time */
    case 5:case 7:case 9:case 18:case 19:police_clip_once(&m->frame,1.f,frames-1.f);break;
    case 16:
        m->police.blend-=.2f;
        if(!(m->police.blend>0.f)){m->police.blend=0.f;police_anim(m,17);}
        break;
    default:police_clip_loop(&m->frame,1.f,frames);break; /* 8, 17 and 20 repeat */
    }
}
static void dog_pace(GangMember *m,const float *par)
{
    /* 094cf8/09521c: two points, +/-20 along the spawn owner's X axis.
       Travel steers by 0x444; the turn pose approaches by 0x38e. */
    if(m->flags&0x40000){m->speed=0;return;}
    m->speed=.648148179f;
    float a=police_rad(m->police.pace_yaw),x=m->police.pace_end?-20.f:20.f;
    float dx=m->police.pace_origin[0]+cosf(a)*x-m->pos[0];
    float dz=m->police.pace_origin[2]-sinf(a)*x-m->pos[2];
    int heading=police_approach(police_bam(m->yaw),police_bam(atan2f(dx,dz)),0x444);
    if(sqrtf(dx*dx+dz*dz)<=par[12])m->police.pace_end=1-m->police.pace_end;
    float angle=police_rad(heading);
    m->pos[0]+=sinf(angle)*m->speed;m->pos[1]+=m->police.vy;m->pos[2]+=cosf(angle)*m->speed;
    int wanted=(short)(heading-m->police.pace_yaw);
    m->police.head=(short)police_approach(m->police.head,wanted,0x38e);
    if(m->police.head>16384)m->police.head=16384;
    if(m->police.head< -16384)m->police.head=-16384;
    /* 0746f4 turns the dog once the step is finished. */
    if(!m->police.stride)m->yaw=angle;
}
static void dog_release_fall(GangMember *m,int anim)
{
    m->pos[1]+=m->police.vy;
    if(m->anim==16 || m->anim==17)police_anim(m,anim);
    if(!(m->flags&0x80)) {
        m->state=19;m->pitch=0;police_anim(m,5);m->speed=0;m->flags&=~4;
    }
    m->yaw=m->visual_yaw;
}
