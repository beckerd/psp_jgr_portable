#include <assert.h>
#include "../src/player.c"
#include "rival_body.h"
#include "poison_route.h"
/* Host pointer width differs from the PSP HUD tables. */
int TRICK_POINTS[20],TRICK_BONUS[16];
const char *TRICK_NAMES[7][30];
unsigned char TRICK_AIR_IDS[16][2][4];

static int receive_contact(Player *p,enum PlayerRivalRole role,int mode,int yaw,
                           float partner_speed,unsigned mission_flags)
{
    return player_queue_rival(p,role,mode,yaw,partner_speed,mission_flags) &&
           player_apply_rival_contact(p);
}

static Player skater(int character)
{
    Player p;
    player_init(&p,0,0,0);
    player_set_character(&p,character);
    p.onground=1;
    p.speed=3;
    p.combo=4;
    return p;
}

static void body_contacts(void)
{
    Player p=skater(0),q=skater(1);
    RivalBody a,b;
    RivalBodyContact first={0},second={0};
    float speed;
    int mode,yaw;
    rival_body_skater(&a,&p,NULL);
    rival_body_skater(&b,&q,NULL);
    q.x=a.radius+b.radius+.5f;
    rival_body_skater(&b,&q,NULL);
    assert(!rival_body_pair(&a,&b,&first,&second));
    assert(!rival_body_resolve(&first,&p,&mode,&yaw,&speed));
    q.x=a.radius+b.radius;
    rival_body_skater(&b,&q,NULL);
    assert(!rival_body_pair(&a,&b,&first,&second));

    /* A skater passing overhead on another floor cannot clip the player.
       A central bump at the same height reaches both eligible recipients. */
    q.x=0;q.y=30;
    rival_body_skater(&b,&q,NULL);
    assert(!rival_body_pair(&a,&b,&first,&second));
    q.y=0;q.z=1;
    rival_body_skater(&b,&q,(const float[3]){0,0,-1});
    assert(rival_body_pair(&a,&b,&first,&second));
    assert(rival_body_resolve(&first,&p,&mode,&yaw,&speed));
    assert(fabsf(speed-2)<1.e-5f);
    assert(receive_contact(&p,PLAYER_HIT_SKATER,mode,yaw,speed,0));
    assert(p.health==100 || p.health==105);
    assert(rival_body_resolve(&second,&q,&mode,&yaw,&speed));
    assert(speed==0);
    int reaction=95+mode%3;
    assert(receive_contact(&q,RIVAL_HIT_PLAYER,mode,yaw,speed,0));
    assert(q.health==110 && q.damage_invincible==120 && q.speed==3);
    assert(q.overlay_logical==reaction && q.logical_motion==0 && q.combo==4);
    for(int tick=0;tick<120;tick++) {
        assert(!receive_contact(&q,RIVAL_HIT_PLAYER,mode,yaw,speed,0));
        player_rival_recorded_contact_tick(&q);
    }
    assert(q.damage_invincible==0 && q.overlay_motion==-1);
    assert(receive_contact(&q,RIVAL_HIT_PLAYER,mode,yaw,speed,0));

    first=(RivalBodyContact){0};
    const float far[3]={18,0,0},overhead[3]={0,30,0},near[3]={1,0,0};
    assert(!rival_body_tagger(&a,far,NULL,&first));
    assert(!rival_body_tagger(&a,overhead,NULL,&first));
    assert(!rival_body_resolve(&first,&p,&mode,&yaw,&speed));
    /* The tagger's pickup trigger also works during damage immunity. */
    assert(rival_body_tagger(&a,near,NULL,NULL));
    assert(rival_body_tagger(&a,near,NULL,&first));
    assert(rival_body_resolve(&first,&p,&mode,&yaw,&speed) && speed==0 && mode%3!=0);

    /* A standing skater may flinch, but cannot deliver the hard frontal
       knockdown just because their feet line up with the receiver. */
    rival_body_skater(&b,&q,NULL);
    first=(RivalBodyContact){0};
    assert(rival_body_pair(&a,&b,&first,NULL));
    assert(rival_body_resolve(&first,&p,&mode,&yaw,&speed) && speed==0 && mode%3!=0);
}

static void passing_skaters(void)
{
    Player p=skater(0),q=skater(1);
    RivalBody a,b;
    const int32_t heading[3]={0};
    const float offsets[]={0,4,-4,12};
    const int groups[]={0,1,2,-1};
    for(unsigned pass=0;pass<4;pass++) {
        int contacts=0;
        q.x=offsets[pass];
        for(int tick=0;tick<8;tick++) {
            p.z=(tick-3.5f)*4.5f;q.z=-p.z;
            const float prev_a[3]={0,0,p.z-4.5f},prev_b[3]={q.x,0,q.z+4.5f};
            rival_body_skater(&a,&p,prev_a);rival_body_skater(&b,&q,prev_b);
            RivalBodyContact hit={0};
            if(!rival_body_pair(&a,&b,&hit,NULL))continue;
            int mode,yaw;float speed;
            assert(rival_body_resolve_angles(&hit,heading,&mode,&yaw,&speed));
            assert(mode%3==groups[pass] && fabsf(speed-4.5f)<1.e-5f);
            contacts++;
        }
        assert((contacts>0)==(groups[pass]>=0));
    }
}

static void recorded_contact(void)
{
    /* Two decoded route samples after the same relocation used on segment
       switches. A completed sample must retire the relocation guard. */
    unsigned char frames[2][428]={{0}};
    float base[120]={0};
    TitleRoute route={.image=frames[0],.cache=frames[0],.cache_count=2,.count=2,
                      .stride=sizeof frames[0],.base=base,.section={0,2,2}};
    for(unsigned i=0;i<2;i++) {
        frames[i][18]=1;
        frames[i][56]=i+1;
    }
    Player p=skater(1);
    rival_recorded_start(&p,(const float[3]){1,2,3},(const int32_t[3]){0},0);
    assert(p.reset_query);
    assert(recorded_rival_apply(&route,0,0,&p,NULL,1,NULL,NULL));
    assert(!p.reset_query);
    assert(player_queue_rival(&p,RIVAL_HIT_PLAYER,2,0,0,0));
    assert(!p.damage_invincible && p.overlay_ticks==0);
    assert(recorded_rival_apply(&route,0,1,&p,NULL,1,NULL,NULL));
    assert(p.logic_tick==2 && p.health==110 && p.damage_invincible==119);
    assert(p.overlay_motion==97 && p.overlay_blend>0 && p.logical_motion==0);
}

static void tagged_donor(void)
{
    Player p=skater(1);
    p.x=-82.455925f;p.y=94.4999924f;p.z=-670.094666f;p.speed=2.12088776f;
    p.logic_tick=21;p.logical_motion=7;p.frame=26;
    MOTION_SPEC[19][0].rate=1;
    PLAYER_CLIP_FRAMES[1][19]=60;
    for(int tick=1;tick<=40;tick++) {
        assert(player_queue_rival(&p,RIVAL_HIT_PLAYER,0,0,3.f,0));
        player_rival_tagged_tick(&p);
        assert(p.state==11 && p.logical_motion==19 && p.frame==tick && p.logic_tick==21u+tick);
        assert(p.x==-82.455925f && p.y==94.4999924f && p.z==-670.094666f);
        assert(p.px==p.x && p.py==p.y && p.pz==p.z && p.speed==2.12088776f);
        assert(!p.rival_contact.pending && !p.damage_invincible && p.overlay_motion<0);
    }
}

static void interrupt_graffiti(void)
{
    for(int mode=0;mode<=1;mode++) {
        Player p=skater(0);
        p.state=5;p.spray_active=1;
        Spot spot={.active=1,.started=1,.camera_valid=1,.nstrokes=3,.stroke=1};
        Graffiti g={.spots=&spot,.n=1,.mg_active=1,.cancount=4,
                    .actor=player_spray_actor,.actor_context=&p};
        assert(player_queue_rival(&p,PLAYER_HIT_SKATER,mode,0,2,0));
        assert(!graffiti_update_input(&g,0,0,0,0,0,0,0,0,0,1.f/30.f));
        assert(!g.mg_active && !p.spray_active && g.cancount==4);
        assert(spot.stroke==1 && !spot.complete && !spot.tagged);
        assert(p.health==(mode==0 ? 100:105) && p.damage_invincible==119);
        assert(p.state==(mode==0 ? 6:1) && !p.rival_contact.pending);
    }
    Player p=skater(0);
    p.state=5;p.spray_active=1;p.tagger_contact_cooldown=1;
    Spot spot={.active=1,.started=1,.camera_valid=1,.nstrokes=2,.stroke=2};
    Graffiti g={.spots=&spot,.n=1,.mg_active=1,.mg_wait=2,.cancount=3,
                .actor=player_spray_actor,.actor_context=&p};
    assert(player_queue_rival(&p,PLAYER_HIT_TAGGER,0,0,0,0));
    assert(graffiti_update_input(&g,0,0,0,0,0,0,0,0,0,1.f/30.f));
    assert(p.spray_active && !p.rival_contact.pending && !p.tagger_contact_cooldown);
    assert(player_queue_rival(&p,PLAYER_HIT_TAGGER,0,0,0,0));
    assert(!graffiti_update_input(&g,0,0,0,0,1,0,0,0,0,1.f/30.f));
    assert(!p.spray_active && p.state==6 && p.health==110 && p.tagger_contact_cooldown==119);
    assert(spot.complete && spot.tagged && g.tagged==1 && g.events==GRAFFITI_TAG && g.cancount==3);
}

static void fresh_graffiti_press(void)
{
    for(int kind=PLAYER_HIT_TAGGER;kind<=PLAYER_HIT_SKATER;kind++) {
        for(int large=0;large<=1;large++)for(int mode=0;mode<=1;mode++) {
            Player p=skater(0);
            Spot spot={.active=1,.camera_valid=1,.source_data=1,.nstrokes=large};
            Graffiti g={.spots=&spot,.n=1,.cancount=3,.actor=player_spray_actor,.actor_context=&p};
            assert(player_queue_rival(&p,kind,mode,0,2,0));
            int pressed=!player_rival_blocks_spray(&p);
            assert(pressed==(mode==1));
            int hold=graffiti_update(&g,0,0,0,0,pressed,0,0,0,0,1.f/30.f);
            assert(hold==(large && pressed) && !!spot.started==pressed);
            assert(g.cancount==3-(pressed && !large));
            if(hold) {
                assert(p.state==5 && p.spray_active && p.logic_tick==1);
                assert(!p.rival_contact.pending);
                if(kind==PLAYER_HIT_SKATER)assert(p.health==105 && p.damage_invincible==119);
                else assert(p.health==110 && p.tagger_contact_cooldown==119 && p.effects.tagger_impact_ticks>0);
            } else {
                assert(p.rival_contact.pending && !p.damage_invincible);
                assert(player_apply_rival_contact(&p));
                assert((p.state==6)==!pressed);
                assert(g.events==(pressed ? GRAFFITI_DEFER:0));
            }
        }
    }
}

static void responses(void)
{
    /* Front limb, two sides, and absent movement responses still differ
       in HP cost between the ENEMY capsule and the opposing PLAY skater. */
    Player p=skater(0);
    assert(receive_contact(&p,PLAYER_HIT_TAGGER,2,0,0,0));
    assert(p.health==110 && p.speed==1.5f && p.logical_motion==96 && p.combo==4);
    assert(p.tagger_contact_cooldown==120 && !p.damage_invincible);
    assert(p.effects.tagger_impact_ticks==TAGGER_IMPACT_FRAMES && !p.effects.impact.active);
    assert(!receive_contact(&p,PLAYER_HIT_TAGGER,2,0,0,0));
    assert(receive_contact(&p,PLAYER_HIT_SKATER,11,0,2,0));
    assert(p.health==105 && p.combo==0 && p.damage_invincible==120 && p.speed==1.5f);
    for(int tick=0;tick<120;tick++)damage_clocks(&p);
    assert(!p.tagger_contact_cooldown && !p.damage_invincible);
    assert(receive_contact(&p,PLAYER_HIT_TAGGER,2,0,0,0));

    const int characters[]={0,13,14};
    const int damage[]={5,15,1};
    for(unsigned i=0;i<3;i++) {
        Player hard=skater(characters[i]),stationary=hard,damage_masked=hard;
        assert(receive_contact(&hard,PLAYER_HIT_SKATER,0,0,2,0));
        assert(hard.health==110-2*damage[i] && hard.logical_motion==83);
        assert(hard.effects.impact.active && !hard.effects.tagger_impact_ticks);
        assert(fabsf(hard.speed+3*17.f/18.f)<1.e-5f && hard.combo==0);
        assert(receive_contact(&stationary,PLAYER_HIT_SKATER,0,0,0,0));
        assert(stationary.health==110-damage[i] && stationary.logical_motion==79);
        assert(receive_contact(&damage_masked,PLAYER_HIT_SKATER,0,0,2,2));
        assert(damage_masked.health==110 && damage_masked.damage_invincible==120);
    }

    p=skater(0);
    p.state=2;p.onground=0;p.vy=1;
    assert(receive_contact(&p,PLAYER_HIT_TAGGER,2,0,0,0));
    assert(p.health==110 && p.logical_motion==94 && p.speed==3 && p.vy==1);
    for(int state=3;state<=4;state++) {
        Player disabled=skater(0);
        disabled.state=state;
        for(int role=PLAYER_HIT_TAGGER;role<=RIVAL_HIT_PLAYER;role++)
            assert(!receive_contact(&disabled,role,0,0,2,0));
        assert(disabled.health==110 && !disabled.tagger_contact_cooldown && !disabled.damage_invincible);
    }
}

int main(void)
{
    for(int i=0;i<32768;i++)SH4_SIN[i]=sinf(i*(6.283185307f/65536.f));
    PLAYER_TUNING[0].wall_damage=5;
    PLAYER_TUNING[13].wall_damage=15;
    PLAYER_TUNING[14].wall_damage=1;
    for(int i=0;i<PLAYER_MOTION_COUNT;i++) {
        MOTION_SPEC[i][0].clip=i;
        PLAYER_ANIMATION_REFS[i][0]=i;
        PLAYER_CLIP_FRAMES[1][i]=12;
    }
    body_contacts();
    passing_skaters();
    responses();
    recorded_contact();
    tagged_donor();
    interrupt_graffiti();
    fresh_graffiti_press();
    return 0;
}
