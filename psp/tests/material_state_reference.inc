/* Frozen before local material-state reuse; original command order. */
void material_reference(Chars *c,int ci,const float *xf,const CharPose *poses,int motion,float frame,float alpha,const unsigned short *texture_map,int only_pass)
{
    if ((unsigned)ci>=c->h->n_chars || alpha<=0.f || only_pass < -1 || only_pass > 1) return;
    unsigned plan_kind=alpha<1.f ? 3:2;DrawPlan *plan=NULL;
    if(only_pass>=0) {
        plan=draw_plan_get(c,(unsigned)ci,plan_kind);
        if(!material_plan_has_pass(c,(unsigned)ci,plan_kind,(unsigned)only_pass,plan))return;
    }
    memset(cel_local_valid,0,sizeof cel_local_valid);
    GePalette palette={0};
    const JgcChar *ch=&c->chars[ci];float (*mats)[16]=material_matrices;
    final_indexed_begin(c,ch);
    if (ch->nbones>CHAR_RENDER_MAX_BONES || c->vert_stride<28) return;
    unsigned started=render_clock();
    if(!poses && !unposed_actor_visible(c,(unsigned)ci,xf)){bounds_us+=render_clock()-started;actors_culled++;return;}
    int mi=!material_bind_pose && ch->nmotions ? (int)ch->motion0+((motion%(int)ch->nmotions)+(int)ch->nmotions)%(int)ch->nmotions : -1;
    mats=prepare_hierarchy(c,(unsigned)ci,xf,poses,mi,frame,-1,0,0,-1,0,0,material_matrices,only_pass>=0);
    pose_us+=render_clock()-started;
    started=render_clock();int visible=posed_actor_visible(c,ch,mats,0);
    bounds_us+=render_clock()-started;
    if(!visible){actors_culled++;return;}
    const float (*saved_clip_planes)[4]=material_planes;
    int floor_clip=final_floor_bank==c && ci<5 && !material_planes;
    const float (*clip_planes)[4]=floor_clip ? final_floor_view:material_planes;
    unsigned char cross[CHAR_RENDER_MAX_BONES],outside[CHAR_RENDER_MAX_BONES];
    if(clip_planes && (material_selective || floor_clip))material_guard_codes(c,ch,mats,floor_clip ? final_floor_guard:clip_planes,cross,outside);
    unsigned char visible_cross[CHAR_RENDER_MAX_BONES],visible_outside[CHAR_RENDER_MAX_BONES];
    if(batch_planes)material_guard_codes(c,ch,mats,batch_planes,visible_cross,visible_outside);
    float identity[16];m_ident(identity);gu_model(identity);cur_tex=-1;
    if(background_planes)sceGuDisable(GU_DEPTH_TEST);else sceGuEnable(GU_DEPTH_TEST);
    sceGuDisable(GU_ALPHA_TEST);
    /* PVR submits opaque geometry before its translucent list, regardless
       of hierarchy order. This applies to rooms as well as HUD masks:
       garage walls must not overwrite the already-drawn chain-link alpha. */
    if(!plan)plan=draw_plan_get(c,ci,plan_kind);
    for(int pass=0;pass<2;pass++) {
        if(only_pass>=0 && pass!=only_pass)continue;
        DrawPlanCursor it=draw_plan_begin(plan,plan_kind,pass);
        unsigned i,j;DrawPlanEntry *entry;
        while(draw_plan_next(&it,c,ch,&i,&j,&entry)) {
            const JgcBatch *b=&c->batch[j];skin_batch_bone=i;
            if(batch_planes && !posed_batch_visible(c,ch,b,visible_outside))continue;
            int transparent=pass;
            material_planes=clip_planes;
            material_clip_mask=63;
            if(floor_clip)final_clip_profile.batches++;
            if(clip_planes && (material_selective || floor_clip)){
                unsigned any,all;batch_owner_codes(c,ch,b,cross,outside,&any,&all);
                if(floor_clip)final_floor_batch_codes(c,ch,b,mats,&any,&all);
                if(all){if(floor_clip)final_clip_profile.outside_batches++;continue;}
                if(!any)material_planes=NULL;
                else material_clip_mask=floor_clip ? 63:any;
                if(floor_clip){if(any)final_clip_profile.clipped_batches++;else final_clip_profile.safe_batches++;}
            }
            if (transparent) {
                static const int factors[8]={GU_FIX,GU_FIX,GU_OTHER_COLOR,GU_ONE_MINUS_OTHER_COLOR,
                    GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,GU_DST_ALPHA,GU_ONE_MINUS_DST_ALPHA};
                unsigned src=(b->flags&16) ? (b->flags>>5)&7 : 4;
                unsigned dst=(b->flags&16) ? (b->flags>>8)&7 : 5;
                sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,factors[src],factors[dst],src==1 ? 0xffffff : 0,dst==1 ? 0xffffff : 0);
            }
            else fade_blend();
            sceGuDepthMask(transparent || background_planes ? GU_TRUE : GU_FALSE);
            if (b->flags&4) { sceGuDisable(GU_TEXTURE_2D);cur_tex=-1; }
            else if(external_pixels) {
                sceGuEnable(GU_TEXTURE_2D);sceGuTexMode(GU_PSM_4444,0,0,0);
                sceGuTexImage(0,external_width,external_height,external_width,external_pixels);
                sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexFilter(GU_LINEAR,GU_LINEAR);
                sceGuTexWrap(GU_CLAMP,GU_CLAMP);cur_tex=-1;
            } else {
                unsigned t=texture_map ? texture_map[b->tex]:b->tex;
                if(t>=c->h->n_tex)continue;
                sceGuEnable(GU_TEXTURE_2D);if (cur_tex!=(int)t) { bind_tex(c,t);cur_tex=t; }
            }
            if (b->flags&2) sceGuDisable(GU_CULL_FACE);
            else {
                sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CCW);
                /* JGC flag 8 comes from Ninja strip bit 0 (ignore light),
                   not an instruction to reverse the face. Original mode-2
                   dispatch tables 2ab3f0/2ac3f0 use the same triangle
                   emitter with bit 0 set or clear. Only strip bit 0x10
                   selects their two-sided emitters. The generic material
                   pass must not apply the character hull debug heuristic. */
            }
            int sorted=transparent && material_sort_forward;
#if JGR_ACTOR_TIMING_FORCE
            unsigned ge_started=render_clock();
            int ge_handled=!sorted && alpha==1.f && draw_ge_skin(c,ch,b,mats,&palette);
            ge_skin_us+=render_clock()-ge_started;
            if(ge_handled)continue;
#else
            if(!sorted && alpha==1.f && draw_ge_skin(c,ch,b,mats,&palette))continue;
#endif
            if(final_cel_packet_draw(c,ch,b,mats,alpha,sorted))continue;
            DrawVert *v=skin_batch(c,ch,b,mats);
            if (alpha<1.f) for (unsigned k=0;k<b->n_vert;k++)
                v[k].color=(v[k].color&0xffffffu)|((unsigned)((v[k].color>>24)*alpha)<<24);
            const unsigned short *indices=chars_batch_indices(c,b);
            if(sorted)indices=material_depth_indices(v,indices,b->n_idx);
#if JGR_ACTOR_TIMING_FORCE
            unsigned skin_started=render_clock();
#endif
            draw_skin(c,b,v,indices);
            final_cel_packet_end();
#if JGR_ACTOR_TIMING_FORCE
            draw_skin_us+=render_clock()-skin_started;
#endif
        }
    }
    material_planes=saved_clip_planes;
    material_clip_mask=63;
    sceGuDepthMask(GU_FALSE);sceGuDisable(GU_BLEND);state_end();
}