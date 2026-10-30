/* Frozen pre-bound prop traversals: compare both geometry and following state. */

static void shibuya_gates_draw_reference(ShibuyaGates *g,const float eye[3],const float forward[3],const float planes[6][4],int pass)
{
    if(!g)return;
    unsigned order[BARRIER_COUNT],count=0;float depth[BARRIER_COUNT];
    for(unsigned i=0;i<BARRIER_COUNT;i++)if(g->barriers[i].active){
        const float *p=barrier_placements[i].position;float d=0;for(int k=0;k<3;k++)d+=(p[k]-eye[k])*forward[k];
        unsigned at=count++;
        if(pass==1)while(at && depth[at-1]<d){order[at]=order[at-1];depth[at]=depth[at-1];at--;}
        order[at]=i;depth[at]=d;
    }
    /* 02f748..02f764 -> 0c3828: original Shibuya normal light. */
    const CharLight light={{-1.f,-.71f,-1.f},.95f,.47f,{0xffffffffu,0},0};
    chars_scene_lighting(&light,NULL);chars_world_frustum(planes);
    for(unsigned j=0;j<count;j++){
        Barrier *b=g->barriers+order[j];
        if(!chars_material_pass_present(&g->model,0,pass))continue;
        /* Idle bind pose, root and light are immutable for this owner.
           Reactions bypass the cache; returning to idle restores identical
           inputs. Bank release invalidates entries before owner reuse. */
        chars_material_cache_scope(!b->phase ? b:NULL,1);
        if(b->phase)chars_draw_material_pass_clipped(&g->model,0,b->root,0,b->frame,pass,planes);
        else if(chars_static_props_enabled())chars_draw_material_bind_clipped(&g->model,0,b->root,pass,planes);
        else {CharPose bind;chars_sample_pose(&g->model,g->model.chars,-1,0,0,&bind);
            chars_draw_material_pose_clipped(&g->model,0,b->root,&bind,pass,planes);}
    }
    chars_material_cache_scope(NULL,0);
    chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);
}

static void city_openings_draw_reference(CityOpenings *h,const float eye[3],const float forward[3],const float planes[6][4],int pass)
{
    if(!h)return;
    const float *v=h->lights[h->sector];
    CharLight light={{v[3],v[4],v[5]},v[6],v[7],{0xff000000u|((unsigned)(v[0]*255)<<16)|((unsigned)(v[1]*255)<<8)|(unsigned)(v[2]*255),0},0};
    chars_scene_lighting(&light,NULL);chars_world_frustum(planes);
    unsigned order[12],count=0;float depth[12];
    for(unsigned i=0;i<h->count;i++)if(h->objects[i].active && h->objects[i].state.phase!=5){
        if(h->types[h->placements[i].type].kind==OPENING_WINDOW && !opening_window_visible(h->sector))continue;
        const float *p=h->placements[i].position;float d=0;
        for(int k=0;k<3;k++){float delta=p[k]-eye[k];d+=delta*forward[k];}
        /* 0ee470 uses 0c284c (player), not 0c2b7c (camera). */
        if(h->types[h->placements[i].type].kind==OPENING_BARRIER && h->objects[i].player_distance2>=80000.f)continue;
        unsigned at=count++;if(pass==1)while(at && depth[at-1]<d){order[at]=order[at-1];depth[at]=depth[at-1];at--;}
        order[at]=i;depth[at]=d;
    }
    for(unsigned j=0;j<count;j++){
        unsigned i=order[j],ci=h->placements[i].type;
        if(!chars_material_pass_present(&h->models,ci,pass))continue;
        OpeningObject *o=h->objects+i;float root[16];memcpy(root,o->root,sizeof root);
        for(int k=0;k<3;k++)root[k*4+2]*=o->state.mirror;
        int idle=o->state.phase<2 && (h->stage==1 || h->types[ci].kind==OPENING_WINDOW || h->types[ci].kind==OPENING_REACTIVE);
        int retained=chars_static_props_enabled() && idle;
        /* The bind pose/root are immutable; sector light and mirror are
           explicit cache revisions. Every animated phase bypasses this. */
        chars_material_cache_scope(retained ? o:NULL,1+(h->sector<<1)+(o->state.mirror<0));
        if(retained)chars_draw_material_bind_clipped(&h->models,ci,root,pass,planes);
        else if(h->stage==1 || ((h->types[ci].kind==OPENING_WINDOW || h->types[ci].kind==OPENING_REACTIVE) && o->state.phase<2)){
            const JgcChar *ch=h->models.chars+ci;CharPose pose[28];
            for(unsigned b=0;b<ch->nbones;b++){
                chars_sample_pose(&h->models,ch,-1,0,b,pose+b);
                if(h->stage==1 && o->state.phase>1)scene_sample_njs(&h->njs,shibuya_door_motions[ci][o->state.variant],o->state.frame,b,0,pose+b);
            }
            chars_draw_material_pose_clipped(&h->models,ci,root,pose,pass,planes);
        }else chars_draw_material_pass_clipped(&h->models,ci,root,0,o->state.frame,pass,planes);
    }
    chars_material_cache_scope(NULL,0);
    chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);
}
