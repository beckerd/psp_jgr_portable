/* Appended to the instrumented production player.c by test_player_body_scope. */
PlayerBodyNode PLAYER_BODY[16][20];
CharTuning PLAYER_TUNING[16];
SkateAnchor SKATE_ANCHORS[16][29];
unsigned char SKATE_GRIND_MASK[16][2][6],SKATE_DASH_CONTACT[2][28];
float SH4_SIN[32768];
static unsigned comparisons;
static void fixture_tables(void)
{
    for(unsigned i=0;i<32768;i++)SH4_SIN[i]=sinf(i*(6.283185307179586/65536.));
    for(int m=0;m<16;m++) {
        PLAYER_TUNING[m].trick_speed=2;PLAYER_TUNING[m].ramp_launch_speed=1;
        for(int b=0;b<20;b++) {
            PlayerBodyNode *n=&PLAYER_BODY[m][b];n->parent=b?(b-1)/2:-1;
            for(int k=0;k<3;k++) {
                n->pos[k]=(b-k+m)*.125f;n->scale[k]=1.f+k*.125f;
                n->ang[k]=(b+m+k)*37;n->sphere[k]=k*.375f;
            }
            n->sphere[3]=1.f+b*.125f;
        }
        for(int a=0;a<29;a++) {
            SKATE_ANCHORS[m][a].bone=(a*7+m)%20;
            for(int k=0;k<3;k++)SKATE_ANCHORS[m][a].pos[k]=(a+k)*.25f;
        }
        for(int s=0;s<2;s++)for(int g=0;g<6;g++)SKATE_GRIND_MASK[m][s][g]=(g+s)%4;
    }
    for(int s=0;s<2;s++)for(int f=0;f<28;f++)SKATE_DASH_CONTACT[s][f]=(s+f)%3==0;
}
static void fixture_player(Player *p,Chars *bank,int model,unsigned tick)
{
    p->pose_bank=p->spray_bank=bank;p->pose_model=model;p->pose_valid=1;
    p->tun=&PLAYER_TUNING[model];p->state=tick%19==0?10:tick%23==0?11:1;
    p->x=tick*.25f;p->y=2;p->z=model*37.f-tick*.5f;p->yaw=tick*.017f;
    p->visual_valid=tick%2;p->visual_angles[0]=tick*37;p->visual_angles[1]=tick*73;p->visual_angles[2]=tick*113;
    p->onground=tick%3;p->gn[0]=.125f;p->gn[1]=1;p->gn[2]=-.25f;
    p->ramp_active=tick%5==0;p->ramp_rx=127;p->ramp_rz=-231;
    p->spray_variant=tick%7==0;p->overlay_motion=tick%4?3:-1;
    p->overlay_frame=tick*.375f;p->overlay_blend=tick%3==0?1.f:.375f;
    for(unsigned b=0;b<20;b++) {
        chars_sample_pose(bank,bank->chars+model,2,tick*.125f,b,p->pose+b);
        p->pose[b].keyed=b%8; /* Bind-default combinations. */
    }
    p->motion_flags=(tick*17)%256;p->logical_motion=tick%4==0?0:tick%4==1?6:tick%4==2?7:0x38;
    p->mirrored=tick%2;p->grind_pose=tick%6;p->frame=tick%28;p->speed=(tick%8)*.5f;
    p->dash_held=tick%2;p->boost=tick%3;p->sound_contact_override=tick%5==0;
    p->spray_hint_ready=tick%3;p->spray_hint_kind=tick%3;p->spray_active=tick%11==0;
    p->small_spray_active=tick%5==0;
    for(int k=0;k<3;k++){p->small_spray_target[k]=10+k;p->shallow_point[k]=k+.25f;}
    if(tick%13==0){p->effects.impact.active=1;p->effects.impact.frame=0;}
}
static void exact_geometry(Player *p,unsigned mask)
{
    float expected[20][16],actual[20][16];memset(expected,0xa5,sizeof expected);memset(actual,0xa5,sizeof actual);
    assert(player_body_matrices_uncached(p,expected,mask)==20);
    assert(player_body_matrices_masked(p,actual,mask)==20);
    assert(!memcmp(expected,actual,sizeof actual));comparisons++;
    const PlayerBodyGeometry *g=player_body_geometry(p,mask);assert(g);
    for(unsigned b=0;b<20;b++)if(mask&(1u<<b)) {
        float sphere[4];source_point(expected[b],PLAYER_BODY[p->pose_model][b].sphere,sphere);
        sphere[3]=PLAYER_BODY[p->pose_model][b].sphere[3];
        assert(!memcmp(sphere,g->spheres[b],sizeof sphere));comparisons++;
    }
}
static void lifetimes(Chars *bank)
{
    Player p={0};fixture_player(&p,bank,0,1);
    PlayerBodyScope outer;player_body_scope_begin(&outer,&p);
    exact_geometry(&p,1u<<17);
    PlayerBodyScope inner;player_body_scope_begin(&inner,&p);
    exact_geometry(&p,0xfffff);player_body_scope_end(&inner);
    /* Evict the outer actor through more than four unrelated actors. */
    for(int i=0;i<9;i++) {
        Player other={0};fixture_player(&other,bank,i%16,i+2);
        PlayerBodyScope nested;player_body_scope_begin(&nested,&other);
        exact_geometry(&other,1u<<19);player_body_scope_end(&nested);
    }
    exact_geometry(&p,0xfffff);player_body_scope_end(&outer);assert(!player_body_scope);
    /* Same-tick changes, table edits and bank changes after a scope must
       re-resolve; no lifetime key may be just Player*, tick or asset pointer. */
    for(unsigned i=0;i<12;i++) {
        p.x+=.125f;p.pose[i].pos[0]+=.25f;p.overlay_frame+=.125f;
        p.visual_angles[0]+=123;p.spray_variant^=1;
        PLAYER_BODY[0][i].pos[1]+=.125f;
        ((float*)(bank->base+bank->h->off_keys))[i]+=.25f;
        PlayerBodyScope current;player_body_scope_begin(&current,&p);
        exact_geometry(&p,0xfffff);player_body_scope_end(&current);
    }
    p.pose_valid=0;PlayerBodyScope invalid;player_body_scope_begin(&invalid,&p);
    assert(!player_body_geometry(&p,1));player_body_scope_end(&invalid);assert(!player_body_scope);
    assert(!player_body_geometry(NULL,1));p.pose_valid=1;p.pose_model=16;
    assert(!player_body_geometry(&p,1));
}
static void effects(Chars *bank)
{
    unsigned reference_snapshots=0,candidate_snapshots=0,reference_roots=0,candidate_roots=0;
    for(int model=0;model<16;model++) {
        Player reference={0},candidate={0};
        for(unsigned tick=0;tick<96;tick++) {
            fixture_player(&reference,bank,model,tick);fixture_player(&candidate,bank,model,tick);
            SkateInput recorded;const SkateInput *input=NULL;
            if(tick%7==0){effect_live_input(&reference,&recorded);recorded.external[0]=.25f;input=&recorded;}
            float a[2][3],b[2][3];
            scopes_enabled=0;root_calls=snapshot_calls=0;
            player_effects_tick(&reference,input);assert(player_sound_points(&reference,a));
            reference_snapshots+=snapshot_calls;reference_roots+=root_calls;
            scopes_enabled=1;root_calls=snapshot_calls=0;
            PlayerBodyScope scope;player_body_scope_begin(&scope,&candidate);
            player_effects_tick(&candidate,input);assert(player_sound_points(&candidate,b));
            player_body_scope_end(&scope);assert(!player_body_scope);
            candidate_snapshots+=snapshot_calls;candidate_roots+=root_calls;
            assert(snapshot_calls==1); /* One resolved pose, even with nested effects. */
            assert(!memcmp(a,b,sizeof a));assert(!memcmp(&reference,&candidate,sizeof reference));comparisons++;
        }
    }
    assert(candidate_snapshots<reference_snapshots && candidate_roots<reference_roots);
    printf("effects_audio_ticks=1536 snapshots=%u->%u roots=%u->%u\n",
           reference_snapshots,candidate_snapshots,reference_roots,candidate_roots);
}
int main(void)
{
    Chars bank;synthetic(&bank);JgcChar models[16];
    for(int i=0;i<16;i++)models[i]=bank.chars[0];bank.chars=models;
    /* Moderate synthetic channels keep the full effect histories finite. */
    float *pos=(float*)(bank.base+bank.h->off_keys),*scl=pos+32;
    for(int i=0;i<24;i++){pos[i]=(i-12)*.125f;scl[i]=1.f+(i%3)*.0625f;}
    fixture_tables();effects(&bank);lifetimes(&bank);
    printf("body scope checks passed comparisons=%u\n",comparisons);
    free(bank.base);return 0;
}
