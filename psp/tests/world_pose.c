/* Appended to production player.c and the synthetic pose bank by the runner. */
#include "world_pose_reference.inc"
MotionSpec MOTION_SPEC[PLAYER_MOTION_COUNT][2];
short LOCOMOTION_CLIPS[62][2];
int PLAYER_LOW_HEALTH[16];
extern unsigned test_pose_lookups,test_pose_prepares;
static unsigned compares,old_lookups,new_lookups,old_prepares,new_prepares;
static void check(Player *p)
{
    Player a=*p,b=*p;chars_pose_forget();test_pose_lookups=test_pose_prepares=0;
    reference_animation_pose(&a);old_lookups+=test_pose_lookups;old_prepares+=test_pose_prepares;
    chars_pose_forget();test_pose_lookups=test_pose_prepares=0;
    animation_pose(&b);new_lookups+=test_pose_lookups;new_prepares+=test_pose_prepares;
    assert(!memcmp(&a,&b,sizeof a));*p=b;compares++;
}
static void spans(Chars *bank)
{
    for(unsigned test=0;test<256;test++) {
        chars_pose_forget();int motion=test%32;float frame=(int)test*.375f-23.f;
        /* Test both channel-only and matrix-bearing prefetched requests. */
        if(test&1)chars_pose_prefetch_channels(bank,0,motion,frame);
        else if(test&2)chars_pose_prefetch(bank,0,motion,frame);
        chars_pose_submit();CharSampleSpan span;chars_sample_span_begin(bank,bank->chars,motion,frame,&span);
        for(unsigned bone=0;bone<24;bone++) {
            CharPose a,b;chars_sample_pose(bank,bank->chars,motion,frame,bone,&a);
            chars_sample_span(&span,bone,&b);assert(!memcmp(&a,&b,sizeof a));compares++;
            chars_overlay_pose(bank,bank->chars,motion,frame,bone,.375f,&a);
            chars_overlay_span(&span,bone,.375f,&b);assert(!memcmp(&a,&b,sizeof a));compares++;
        }
        chars_pose_forget(); /* Same addresses, new underlying data. */
        ((float *)(bank->base+bank->h->off_keys))[test%24]+=.015625f;
    }
}
int main(void)
{
    Chars bank,other;synthetic(&bank);synthetic(&other);
    for(unsigned r=0;r<62;r++){LOCOMOTION_CLIPS[r][0]=r%32;LOCOMOTION_CLIPS[r][1]=(r+9)%32;}
    for(unsigned i=0;i<PLAYER_MOTION_COUNT;i++)for(unsigned m=0;m<2;m++)MOTION_SPEC[i][m].type=i%8;
    for(unsigned i=0;i<16;i++)PLAYER_LOW_HEALTH[i]=3;
    Player p={.pose_bank=&bank,.spray_bank=&other,.pose_motion2=-1,.pose_entry_weight=1};
    float speeds[]={0.f,.4f,0x1.da12f6p-2f,.6f,0x1.da12f6p-1f,1.2f,1.7f,0x1.da12f6p+0f,2.f,0x1.284bdap+1f,4.f};
    float weights[]={0.f,1.f,.375f,.99999f,.00001f};
    for(unsigned i=0;i<4096;i++) {
        p.speed=speeds[i%11];p.pose_frame=(float)((int)i-2000)*.125f;
        if(i%31==0)p.pose_frame=-0.f;
        p.pose_motion=i%32;p.pose_motion2=i%3 ? (i+1)%32:-1;p.pose_frame2=p.pose_frame+.375f;
        p.pose_blend=weights[i%5];p.pose_dash=weights[(i/5)%5];p.pose_boost=weights[(i/25)%5];
        p.skate_lean=i%3==0 ? 0.f:i%3==1 ? .75f:-.375f;p.mirrored=i%13==0;
        p.logical_motion=i%8;p.spray_variant=i%7==0;p.health=i%6;
        p.pose_entry_weight=weights[(i/125)%5];memcpy(p.entry_pose,p.pose,sizeof p.pose);
        check(&p);
    }
    assert(new_lookups<old_lookups/10 && new_prepares<=old_prepares);
    printf("animation lookup=%u->%u cursor preparation=%u->%u\n",old_lookups,new_lookups,old_prepares,new_prepares);
    spans(&bank);
    /* Shared motions use the owner's key storage and the local bind bones. */
    other.h->n_motions=0;other.chars->nmotions=0;assert(!chars_share_motions(&other,&bank,0));spans(&other);
    chars_pose_forget();free(bank.base);free(other.base);
    printf("world pose checks passed comparisons=%u\n",compares);return 0;
}
