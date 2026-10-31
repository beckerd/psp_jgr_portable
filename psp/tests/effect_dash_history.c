/* Appended to player.c with an always-prepared effect path as the oracle. */
static void same_effects(const SkateEffects *a,const SkateEffects *b)
{
    SkateEffects x=*a,y=*b;
    assert(x.dash_age==y.dash_age && x.dash_age>=0 && x.dash_age<=3);
    /* Only samples older than the current age are unreachable by drawing
       or a future restart. Retain age one's sample even while invisible. */
    for(unsigned side=0;side<2;side++)for(unsigned i=(unsigned)x.dash_age;i<3;i++) {
        memset(x.dash_points[side][i],0,sizeof x.dash_points[side][i]);
        memset(y.dash_points[side][i],0,sizeof y.dash_points[side][i]);
    }
    assert(!memcmp(&x,&y,sizeof x));comparisons++;
}
int main(void)
{
    Chars bank;synthetic(&bank);JgcChar models[16];
    for(unsigned i=0;i<16;i++)models[i]=bank.chars[0];bank.chars=models;
    float *pos=(float *)(bank.base+bank.h->off_keys),*scl=pos+32;
    for(int i=0;i<24;i++){pos[i]=(i-12)*.125f;scl[i]=1.f+(i%3)*.0625f;}
    fixture_tables();unsigned bones[2]={0},ages=0;
    static const unsigned char dash[16]={0,1,0,1,1,0,1,1,1,0,0,1,0,0,0,0};
    for(int model=0;model<16;model++) {
        Player actors[2]={{0}};
        for(unsigned tick=0;tick<192;tick++) {
            SkateInput recorded[2];float sound[2][2][3];
            for(unsigned variant=0;variant<2;variant++) {
                test_variant=variant;Player *p=actors+variant;
                fixture_player(p,&bank,model,tick);
                if(tick<64){p->state=1;p->motion_flags=0;p->dash_held=0;}
                else if(tick<128){p->state=1;p->motion_flags=64;p->dash_held=dash[tick%16];}
                const SkateInput *input=NULL;
                /* The complete replay/export input must not depend on
                   whether the live actor skipped its hidden history. */
                if(tick%7==0) {
                    effect_live_input(p,recorded+variant);
                    recorded[variant].external[0]=.25f;
                    input=recorded+variant;
                }
                unsigned before=player_profile.body_prepared_bones;
                PlayerBodyScope scope;player_body_scope_begin(&scope,p);
                if(variant)player_effects_tick(p,input);else reference_player_effects_tick(p,input);
                assert(player_sound_points(p,sound[variant]));player_body_scope_end(&scope);
                assert(!player_body_scope);bones[variant]+=player_profile.body_prepared_bones-before;
            }
            if(tick%7==0)assert(!memcmp(recorded,recorded+1,sizeof recorded[0]));
            assert(!memcmp(sound,sound+1,sizeof sound[0]));
            same_effects(&actors[0].effects,&actors[1].effects);
            ages|=1u<<actors[1].effects.dash_age;
        }
    }
    assert(ages==15 && bones[1]<bones[0]);
    printf("dash history checks passed: updates=%u prepared_bones=%u/%u all_ages=1\n",comparisons,bones[0],bones[1]);
    free(bank.base);return 0;
}
