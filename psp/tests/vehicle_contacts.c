/* Appended to the actual player TU: compare collision/history, not a mock pose. */
#include "pathplayer.c"
#include "world_contacts_reference.inc"
PlayerBodyNode PLAYER_BODY[16][20];
float SH4_SIN[32768];
unsigned char test_groups[20] __asm__("jgr_data_mixed_traffic_contact_h__groups_0_groups")={1,2,3,1,2,3,1,2,3,1,2,3,1,2,3,1,2,3,1,2};
static void setup_bank(Chars *c)
{
    unsigned char *data=calloc(1,16384);assert(data);
    *c=(Chars){.base=data};c->h=(void *)data;
    *c->h=(JgcHeader){.n_chars=16,.n_bones=20,.n_motions=1,.off_chars=128,.off_bones=1024,.off_motions=4096,.off_keys=8192};
    c->chars=(void *)(data+128);c->bones=(void *)(data+1024);c->motions=(void *)(data+4096);
    for(unsigned i=0;i<16;i++)c->chars[i]=(JgcChar){.nbones=20,.nmotions=1};
    c->motions[0]=(JgcMotion){.nframes=2,.chan0=5000};
    JgcChan *channels=(void *)(data+5000);
    for(unsigned b=0;b<20;b++)channels[b]=(JgcChan){.npos=2,.nscl=2,.nang=2,.off_pos=0,.off_scl=64,.off_ang=128};
    float *pos=(void *)(data+8192),*scale=(void *)(data+8192+64);short *angle=(void *)(data+8192+128);
    for(unsigned i=0;i<6;i++){pos[i]=i*.15f;scale[i]=.9f+i*.01f;angle[i]=i*27;}
    for(unsigned i=0;i<32768;i++)SH4_SIN[i]=sinf(i*(6.283185307179586/65536.));
    for(unsigned m=0;m<16;m++)for(unsigned b=0;b<20;b++) {
        PlayerBodyNode *n=&PLAYER_BODY[m][b];n->parent=b ? (b-1)/2:-1;n->attribute=b;
        for(unsigned k=0;k<3;k++){n->pos[k]=(b%3-1.f)*.3f;n->scale[k]=1;n->ang[k]=(b+k+m)*13;n->sphere[k]=k*.05f;}
        n->sphere[3]=b%5 ? 1.5f:0;
    }
}
static void setup_player(Player *p,Chars *bank,unsigned tick)
{
    *p=(Player){.pose_valid=1,.pose_model=tick%16,.pose_bank=bank,.overlay_motion=-1};
    p->x=856.49f+sinf(tick*.031f)*8;p->y=49.86f;p->z=-905.68f+cosf(tick*.017f)*8;p->yaw=tick*.013f;
    p->visual_valid=tick%2;p->visual_angles[0]=tick*31;p->visual_angles[1]=tick*103;p->visual_angles[2]=tick*47;
    p->onground=tick%3;p->gn[0]=.1f;p->gn[1]=1;p->gn[2]=-.2f;
    p->ramp_active=tick%11==0;p->ramp_rx=127;p->ramp_rz=-91;
    p->portal_translation[0]=tick%37==0 ? 400.f:0.f;
    if(tick%17==0){p->overlay_motion=0;p->overlay_blend=.375f;p->overlay_frame=tick*.125f;}
    for(unsigned b=0;b<20;b++) {
        CharPose *q=p->pose+b;q->keyed=b%8;
        for(unsigned k=0;k<3;k++){q->pos[k]=sinf(tick*.07f+b+k)*.5f;q->scl[k]=b%3==0 ? -.8f:1.02f;q->ang[k]=tick*17+b*11+k*3;}
    }
}
static void setup_world(PathWorld *w,const Player *player,unsigned tick)
{
    w->count=tick%53==0 ? 0:tick%11==0 ? 64:4;w->defer_bodies=tick%2;
    for(unsigned i=0;i<w->count;i++) {
        unsigned slot=(i*17+tick)%64;w->order[i]=slot;PathInstance *p=w->slots+slot;
        *p=(PathInstance){.active=1,.body_valid=1,.steps=1,.body_flags=24};
        p->task.handle=0x20000000u|((tick+1)<<6)|slot;
        float x=player->x+(tick%60<40 ? 5000.f:(int)i*2.f-3.f),z=player->z+sinf(tick*.1f);
        if(tick%41==0)p->active=0;
        for(unsigned v=0;v<8;v++) {
            static const float unit[8][3]={{-1,-1,-1},{1,-1,-1},{1,-1,1},{-1,-1,1},{-1,1,-1},{1,1,-1},{1,1,1},{-1,1,1}};
            p->body[v*3]=x+unit[v][0]*2;p->body[v*3+1]=player->y-unit[v][1]*2;p->body[v*3+2]=z+unit[v][2]*2;
        }
        p->body_center[0]=x;p->body_center[1]=player->y;p->body_center[2]=z;
        for(unsigned k=0;k<3;k++)p->body_old_center[k]=p->body_center[k]-.125f;
        memcpy(p->body_bounds,p->body_center,12);p->body_bounds[3]=4;
        memcpy(p->body_coarse,p->body_bounds,16);
        if(tick%47==0 && i==1)p->body_coarse[3]=INFINITY;
    }
}
static void evict(Player *p)
{
    for(unsigned i=0;i<5;i++){Player other=*p;other.x+=10000.f+i*100;assert(player_body_geometry(&other,0xfffff));}
}
/* The vehicle reaction (051f0c): 0559ac's angle is the original's travel
   angle, and with the response's speed the skater leaves along the line
   from where the vehicle was to where the limb was, away from the
   vehicle, whichever way the skater faced. Made-up places. */
static void vehicle_throw_rules(void)
{
    const float limb[3]={6,1,.5f},vehicle[3]={1,0,0},before[3]={0,0,0};
    for(int back=0;back<2;back++) {
        SourceActorContact c;source_actor_contact(&c,limb,limb,1,vehicle,before,24);
        /* the skater's (0,0,-10), turned: toward the vehicle, then away from it */
        const float forward[3]={back ? 10.f:-10.f,0,0};
        int yaw=0,mode=traffic_contact_direction(&c,1,forward,player_bam_atan2,&yaw);
        assert(mode==(back ? 6:0));
        VehicleResponse r=vehicle_response(mode,0,0,10.f,40);
        assert(r.motion==(back ? 87:84) && (back ? r.speed>0:r.speed<0));
        float heading=vehicle_travel_yaw(yaw),step[2]={sinf(heading)*r.speed,cosf(heading)*r.speed};
        float away[2]={limb[0]-before[0],limb[2]-before[2]},length=sqrtf(away[0]*away[0]+away[1]*away[1]);
        assert((step[0]*away[0]+step[1]*away[1])/length>fabsf(r.speed)*.999f);
    }
}
#ifndef VEHICLE_CONTACT_CASES
#define VEHICLE_CONTACT_CASES 960u
#endif
int main(void)
{
#ifdef __PSP__
    assert(freopen("vehicle-contact-result.txt","wb",stdout));setvbuf(stdout,NULL,_IONBF,0);puts("START");
#endif
    Chars bank;setup_bank(&bank);PathWorld *w=calloc(1,sizeof *w);assert(w);
    PathPlayerContacts reference={0},candidate={0};unsigned hits=0,far=0,near=0,before_bones=0,after_bones=0,checks=0;
    for(unsigned tick=0;tick<VEHICLE_CONTACT_CASES;tick++) {
        Player p;setup_player(&p,&bank,tick);setup_world(w,&p,tick);
        /* Exercise default/reference transitions while a deferred pose lives. */
        pathplayer_near_mode(tick%97!=0);
        if(tick%71==0)reference.valid=candidate.valid=0;
        if(tick%79==0)p.pose_valid=0;
        if(p.pose_valid)evict(&p);
        unsigned before=player_profile.body_prepared_bones;
        int a=reference_pathplayer_sample(&reference,w,&p);before_bones+=player_profile.body_prepared_bones-before;
        if(p.pose_valid)evict(&p);
        before=player_profile.body_prepared_bones;unsigned skip=vehicle_contact_work[1];
        int b=pathplayer_sample(&candidate,w,&p);unsigned built=player_profile.body_prepared_bones-before;after_bones+=built;
        assert(a==b);hits+=reference.contacts;
        /* Inspect a COPY: validation must not resolve live deferred state. */
        PathPlayerContacts actual=candidate;pathplayer_resolve_previous(&actual);
        if(actual.valid)assert(!memcmp(reference.previous,actual.previous,sizeof actual.previous));
        assert(reference.valid==actual.valid && reference.contacts==actual.contacts && reference.limbs==actual.limbs && reference.handle==actual.handle && reference.group==actual.group && reference.samples==actual.samples && reference.speed==actual.speed && reference.mode==actual.mode && reference.yaw==actual.yaw);
        if(vehicle_contact_work[1]!=skip){far++;assert(built==0);}
        else near++;
        checks++;
    }
    assert(hits && far>VEHICLE_CONTACT_CASES/2 && near>VEHICLE_CONTACT_CASES/5 && after_bones<before_bones);
    /* Fully distant, cold cache: no matrix/sphere request at all. */
    Player p;setup_player(&p,&bank,1);setup_world(w,&p,1);pathplayer_near_mode(1);evict(&p);
    unsigned before=player_profile.body_prepared_bones,queries=vehicle_contact_work[2];
    assert(!pathplayer_sample(&candidate,w,&p));
    assert(player_profile.body_prepared_bones==before && vehicle_contact_work[2]==queries);
    vehicle_throw_rules();
    printf("vehicle contact checks passed samples=%u contacts=%u far=%u exact=%u body_bones=%u->%u distant_cold_body_queries=0 history_and_responses_identical=1\n",checks,hits,far,near,before_bones,after_bones);
    free(w);free(bank.base);
#ifdef __PSP__
    puts("END errors=0");fclose(stdout);sceKernelExitGame();
#endif
    return 0;
}
