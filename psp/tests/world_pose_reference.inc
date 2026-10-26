/* Frozen before the player/world audit; blend order and per-bone lookups. */
static void reference_sample_ref(const Player *p,int ref,float frame,unsigned bone,CharPose *out)
{
    const Chars *c=p->spray_variant && p->spray_bank ? p->spray_bank:p->pose_bank;
    const JgcChar *ch=&c->chars[c==p->pose_bank ? p->pose_model:0];
    chars_sample_pose(c,ch,ch->motion0+locomotion_clip(p,ref),frame,bone,out);
}
static void reference_mix_ref(const Player *p,int a,int b,float frame,float weight,unsigned bone,CharPose *out)
{
#if PLAYER_NATIVE_POSE_ENDPOINTS
    /* Both runtime and setup blends use these exact endpoint rules.
       Do not sample a pose that the blend immediately discards. */
    if(weight==0.f){reference_sample_ref(p,a,frame,bone,out);return;}
    if(weight==1.f){reference_sample_ref(p,b,frame,bone,out);return;}
#endif
    CharPose other;reference_sample_ref(p,a,frame,bone,out);reference_sample_ref(p,b,frame,bone,&other);
    chars_blend_pose(out,&other,weight);
}
/* FUN_8c03ffa8 / 040380. Two speed-dependent skating trees, each with
   its own turn poses, followed by the six-tick skate/dash transition.
   Preserve the nested blends: a flat weighted sum changes Ninja angles. */
static void reference_skating_pose(const Player *p,unsigned bone,CharPose *out)
{
    float v=p->speed,f=p->pose_frame,w=0.f;int a,b;
    if (p->mirrored) { reference_sample_ref(p,58,(int)f,bone,out);return; }
    CharPose normal,dash,turn,other;
#if PLAYER_NATIVE_POSE_ENDPOINTS
    const int need_normal=p->pose_dash!=1.f,need_dash=p->pose_dash!=0.f;
    if(need_normal){
#endif
    if (v<0x1.da12f6p-2f) a=b=0;
    else if (v<0x1.da12f6p-1f) { a=0;b=1;w=(v-0x1.da12f6p-2f)/0x1.da12f6p-2f; }
    else if (v<0x1.da12f6p+0f) { a=1;b=2;w=(v-0x1.da12f6p-1f)/0x1.da12f6p-1f; }
    else if (v<0x1.284bdap+1f) { a=2;b=3;w=(v-0x1.da12f6p+0f)/0x1.da12f8p-2f; }
    else a=b=3;
    reference_mix_ref(p,a,b,f,w,bone,&normal);
#if PLAYER_NATIVE_POSE_ENDPOINTS
    }
    if(need_dash){
#endif
    if (v<0x1.da12f6p-1f) { a=b=2;w=0.f; }
    else if (v<0x1.284bdap+1f) { a=2;b=3;w=(v-0x1.da12f6p-1f)/0x1.638e38p+0f; }
    else { a=b=3;w=0.f; }
    reference_mix_ref(p,a,b,f,w,bone,&dash);
    if (p->pose_boost>0.f) {
        reference_sample_ref(p,8,f,bone,&other);
        /* 0402b6 writes +5a4, not +5a0; 040380 then rebuilds +5a4.
           Consequently the boost pose affects the dash tree only. */
        chars_blend_pose(&dash,&other,p->pose_boost);
    }
#if PLAYER_NATIVE_POSE_ENDPOINTS
    }
#endif
    if (p->skate_lean!=0.f) {
        int side=p->skate_lean<0.f ? 4 : 6;
#if PLAYER_NATIVE_POSE_ENDPOINTS
        if(need_normal){
#endif
        if (v<0x1.da12f6p-1f) reference_sample_ref(p,side,(int)f,bone,&turn);
        else if (v<0x1.da12f6p+0f) reference_mix_ref(p,side,side+1,f,(v-0x1.da12f6p-1f)/0x1.da12f6p-1f,bone,&turn);
        else reference_sample_ref(p,side+1,(int)f,bone,&turn);
        chars_blend_pose(&normal,&turn,fabsf(p->skate_lean));
#if PLAYER_NATIVE_POSE_ENDPOINTS
        }
        if(need_dash){
#endif
        reference_sample_ref(p,side+1,(int)f,bone,&turn);chars_blend_pose(&dash,&turn,fabsf(p->skate_lean));
#if PLAYER_NATIVE_POSE_ENDPOINTS
        }
#endif
    }
#if PLAYER_NATIVE_POSE_ENDPOINTS
    if(!need_normal){*out=dash;return;}
    if(!need_dash){*out=normal;return;}
#endif
    *out=normal;chars_blend_pose(out,&dash,p->pose_dash);
}
static void reference_animation_pose(Player *p)
{
    if (!p->pose_bank) return;
    const Chars *c=p->spray_variant && p->spray_bank ? p->spray_bank:p->pose_bank;
    const JgcChar *ch=&c->chars[c==p->pose_bank ? p->pose_model:0];
    const MotionSpec *s=&MOTION_SPEC[p->logical_motion][!!p->mirrored];
    for (unsigned bi=0;bi<ch->nbones && bi<64;bi++) {
        CharPose pose,other;
        if (s->type==3 || s->type==4) reference_skating_pose(p,bi,&pose);
        else {
            chars_sample_pose(c,ch,ch->motion0+p->pose_motion,p->pose_frame,bi,&pose);
            if (p->pose_motion2>=0) {
                chars_sample_pose(c,ch,ch->motion0+p->pose_motion2,p->pose_frame2,bi,&other);
                chars_blend_pose(&pose,&other,p->pose_blend);
            }
        }
        if (p->pose_valid && p->pose_entry_weight<1.f) {
            other=p->entry_pose[bi];chars_blend_pose(&other,&pose,p->pose_entry_weight);pose=other;
        }
        p->pose[bi]=pose;
    }
    p->pose_valid=1;
}
