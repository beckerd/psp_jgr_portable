/* Drive the gameplay pad and check the published poses against each skater's PLAY bank. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "player.h"

const char *TRICK_NAMES[7][30];
unsigned char TRICK_GRIND_IDS[16][2][6],TRICK_AIR_IDS[16][2][4];
int TRICK_POINTS[20],TRICK_BONUS[16];
void load_player_tables(void);

static void load_poses(Chars *bank)
{
    FILE *file=fopen("chars.jgc","rb");
    assert(file && !fseek(file,0,SEEK_END));
    long size=ftell(file);
    assert(size>(long)sizeof(JgcHeader) && !fseek(file,0,SEEK_SET));
    bank->base=malloc(size);
    assert(bank->base && fread(bank->base,1,size,file)==(size_t)size);
    fclose(file);
    bank->h=(void *)bank->base;
    assert(!memcmp(bank->h->magic,"JGC2",4) && bank->h->n_chars>=16);
    bank->chars=(void *)(bank->base+bank->h->off_chars);
    bank->bones=(void *)(bank->base+bank->h->off_bones);
    bank->motions=(void *)(bank->base+bank->h->off_motions);
}

static const SceCtrlData neutral={.Lx=128,.Ly=128};

static void tick(Player *p,const Collision *floor,const SceCtrlData *pad,unsigned pressed)
{
    player_update(p,floor,pad,pressed,p->cam_yaw,1.f/30.f);
}

static void check_countdown_start(const Collision *floor,const Chars *bank,int camera_track,int first_control)
{
    Player p;
    player_init(&p,0,0,0);
    player_bind_animation(&p,bank,4);
    p.onground=1;
    player_countdown_begin(&p,camera_track);
    SceCtrlData move=neutral;
    move.Ly=0;
    const unsigned edges=PSP_CTRL_CROSS|GAME_BOOST|GAME_SPRAY;
    const float half_tick=1.f/60.f;
    for(int age=1;age<first_control;age++) {
        unsigned remaining=p.start_wait_ticks;
        move.Buttons=edges;
        player_update(&p,floor,&move,edges,0,0);
        player_update(&p,floor,&move,0,0,half_tick);
        assert(p.start_wait_ticks==remaining && p.logic_tick==(unsigned)(age-1));
        player_update(&p,floor,&move,0,0,half_tick);
        assert(p.start_wait_ticks==remaining-1 && p.logic_tick==(unsigned)age);
        assert(p.x==0.f && p.y==0.f && p.z==0.f && p.speed==0.f && p.vy==0.f);
        assert(!p.boost && !p.camera_reset && !p.pending_pressed && p.logical_motion==0);
    }
    assert(p.state==1 && !p.start_wait_ticks);
    move.Buttons=0;
    tick(&p,floor,&move,0);
    assert(p.state==1 && p.speed>0.f && !p.boost && p.z==0.f);
    tick(&p,floor,&move,0);
    assert(p.z!=0.f);

    player_countdown_begin(&p,camera_track);
    if(first_control>1) {
        /* Restart and catch up a render spanning the release boundary. */
        p.speed=0.f;
        while(p.start_wait_ticks>1)tick(&p,floor,&move,0);
        float z=p.z;
        player_update(&p,floor,&move,PSP_CTRL_CROSS,0,2.f/30.f);
        assert(!p.start_wait_ticks && p.state==1 && p.speed>0.f && p.z==z);
        tick(&p,floor,&move,PSP_CTRL_CROSS);
        assert(p.state==2);
    }
}

static void check_idle(const Collision *floor,const Chars *bank,int character,int model,int low)
{
    Player p;
    player_init(&p,0,0,0);
    player_set_character(&p,character);
    p.health=low ? 1:p.tun->health_max;
    p.mirrored=low;
    p.trick_hud.blocked=1;
    player_bind_animation(&p,bank,model);
    const JgcChar *ch=bank->chars+model;
    unsigned dance_length=bank->motions[ch->motion0+(low ? 78:172)].nframes;
    for(unsigned age=1;age<=360+2*dance_length;age++) {
        tick(&p,floor,&neutral,0);
        int logical=age<180 ? 0:age<360 ? 2:3;
        int clip=low ? 78:logical==0 ? 87:logical==2 ? 88:172;
        unsigned first=logical==0 ? 1:logical==2 ? 180:360;
        unsigned length=bank->motions[ch->motion0+clip].nframes;
        unsigned frame=(age-first+1)%length;
        assert(p.onground && p.speed==0.f && p.idle_ticks==age);
        assert(p.logical_motion==logical && p.pose_motion==clip && p.pose_frame==frame);
        if(age>=first+6) {
            for(unsigned bone=0;bone<ch->nbones;bone++) {
                CharPose want;
                chars_sample_pose(bank,ch,ch->motion0+clip,frame,bone,&want);
                assert(!memcmp(&p.pose[bone],&want,sizeof want));
            }
        }
    }

    SceCtrlData move=neutral;
    move.Ly=0;
    tick(&p,floor,&move,0);
    assert(!p.idle_ticks && p.logical_motion!=3);
    for(int ticks=0;!p.idle_ticks;ticks++) {
        assert(ticks<120);
        tick(&p,floor,&neutral,0);
    }
    assert(p.idle_ticks==1 && p.logical_motion==0);
    for(unsigned age=2;age<180;age++) {
        tick(&p,floor,&neutral,0);
        assert(p.idle_ticks==age && p.logical_motion==0);
    }
    int hand=police_grip_claim(&p.police_grips,1);
    assert(hand>=0);
    for(int ticks=0;ticks<3;ticks++)tick(&p,floor,&neutral,0);
    assert(p.idle_ticks==179 && p.logical_motion==0);
    police_grip_release(&p.police_grips,hand,1);
    tick(&p,floor,&neutral,0);
    assert(p.idle_ticks==180 && p.logical_motion==2);
    for(unsigned age=181;age<=360;age++)tick(&p,floor,&neutral,0);
    assert(p.idle_ticks==360 && p.logical_motion==3);

    SceCtrlData jump=neutral;
    jump.Buttons=PSP_CTRL_CROSS;
    tick(&p,floor,&jump,PSP_CTRL_CROSS);
    assert(p.state==2 && p.logical_motion!=3);
    for(int ticks=0;p.state!=1 || !p.onground;ticks++) {
        assert(ticks<120);
        tick(&p,floor,&neutral,0);
    }
    assert(p.idle_ticks<=1);
    for(unsigned age=p.idle_ticks+1;age<=360;age++) {
        tick(&p,floor,&neutral,0);
        assert(p.idle_ticks==age);
        if(p.contact_protected)
            assert(age<180 && p.logical_motion==70); /* let the landing finish */
        else
            assert(p.logical_motion==(age<180 ? 0:age<360 ? 2:3));
    }
}

static void check_police_recovery(const Collision *floor,const Chars *bank,int character,int model,int steer)
{
    Player p;
    player_init(&p,0,0,0);
    player_set_character(&p,character);
    player_bind_animation(&p,bank,model);
    tick(&p,floor,&neutral,0);
    for(unsigned token=1;token<=3;token++){
        assert(police_grip_claim(&p.police_grips,token)>=0);
        assert(player_police_receive(&p)==(token==3));
    }
    /* Attached enemies release when the knockdown starts. */
    police_grip_begin(&p.police_grips);
    police_grip_end(&p.police_grips);
    SceCtrlData forward=neutral;
    forward.Ly=0;
    int last_phase=0;
    for(unsigned ticks=0;p.state==9;ticks++){
        int phase=p.police_knockdown;
        assert(ticks<600 && phase>=1 && phase<=3);
        if(phase!=last_phase){assert(phase==last_phase+1);last_phase=phase;}
        float before_x=p.x,before_z=p.z;
        tick(&p,floor,steer ? &forward:&neutral,0);
        if(phase==3)assert(p.x==before_x && p.z==before_z);
    }
    assert(last_phase==3 && p.state==1 && p.onground && p.logical_motion==0);
    assert(p.police_getup_grace==(p.damage_invincible>0));
    if(!steer){
        for(int i=0;i<8;i++)tick(&p,floor,&neutral,0);
        assert(p.speed==0.f && p.logical_motion==0);
    }
    tick(&p,floor,&forward,0);
    assert(p.speed>0.f && p.logical_motion==6);
    CharPose first[64];
    memcpy(first,p.pose,sizeof first);
    float x=p.x,z=p.z;
    for(int i=0;i<12;i++)tick(&p,floor,&forward,0);
    assert(p.state==1 && p.logical_motion==6 && (p.x!=x || p.z!=z));
    assert(memcmp(p.pose,first,bank->chars[model].nbones*sizeof *first));
    for(int i=p.damage_invincible;i>0;i--){
        assert(p.police_getup_grace && p.damage_invincible==i);
        tick(&p,floor,&forward,0);
    }
    assert(!p.police_getup_grace);
}

int main(void)
{
    load_player_tables();
    Chars bank={0};
    load_poses(&bank);
    Collision floor={0};
    const ColTri ground={.v={-512,0,-512, 0,0,512, 512,0,-512},.surf=0,.mask=1};
    assert(!col_set_world(&floor,&ground,1));
    const unsigned models[]={4,6,3,2,1,7,10,0,15,8,13,11,12,5,9,14};
    check_countdown_start(&floor,&bank,-1,1);
    check_countdown_start(&floor,&bank,0,60);
    check_countdown_start(&floor,&bank,1,90);
    check_countdown_start(&floor,&bank,2,90);
    for(int character=0;character<16;character++){
        for(int low=0;low<=1;low++)
            check_idle(&floor,&bank,character,models[character],low);
        for(int steer=0;steer<=1;steer++)
            check_police_recovery(&floor,&bank,character,models[character],steer);
    }
    col_free(&floor);
    free(bank.base);
    puts("16 skaters passed idle timing, authored pose loops, low health, skating, grip, get-up and jump checks");
}
