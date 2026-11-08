/* Frozen before staggered prop snapshots/shared frame setup. The earlier
   bound fixture omits only the closed-object rejection gate. */
void kogane_house_draw_reference(KoganeHouse *h,const float eye[3],const float forward[3],const float planes[6][4],
                       const ObjectView *small,const ObjectView *medium,int pass)
{
    if(!h)return;
    FPS_RENDER_DETAIL(house_detail,FPS_RENDER_HOUSE_OTHER);
    unsigned order[HOUSE_COUNT],count=house_draw_order(h,eye,forward,small,medium,pass,order);
    if(!count)return;
    /* 039bxx -> 0c39e0: original per-sector normal light. Imported
       source normals must be shaded here, not left at full white. */
    CharLight light=house_render_light(h);
    chars_scene_lighting(&light,NULL);
    chars_world_frustum(planes);
    chars_material_fast_scope(1);
    for(unsigned draw=0;draw<count;draw++){
        unsigned i=order[draw];
        const HousePlacement *p=house_placements+i;HouseObject *o=h->objects+i;
        float dx=eye[0]-p->position[0],dy=eye[1]-p->position[1],dz=eye[2]-p->position[2];
        int ci=p->type*2+((dx*dx+dy*dy)+dz*dz>=house_lod_distance2);
        if(!chars_material_pass_present(&h->models,ci,pass))continue;
        /* Fixed closed geometry can reject the whole assembly before
           sampling its break/open hierarchy. Always test the live camera;
           animated and reflected states keep their existing bounds. */
        float root[16];memcpy(root,o->root,sizeof root);
        for(int k=0;k<3;k++)root[k*4+2]*=o->state.mirror;
        /* Placement roots are immutable. Compare every remaining input to
           the normal-lit world vertices before reusing them, including
           bind-vs-motion frame zero, reflections, LOD and sector light. */
        house_render_revision(o,ci,h->sector);
        /* Moving leaves/fragments change every tick; keep those uncached
           instead of churning the fixed pool during an opening/break. */
        chars_material_cache_scope(o,o->render_revision);
        int prepared;
        {FPS_RENDER_DETAIL(cache_detail,FPS_RENDER_HOUSE_CACHE);
         prepared=chars_material_prefetch(&h->models,ci,root,o->state.phase ? 0:-1,o->state.frame,0);}
        if(!prepared && o->state.phase!=0 && o->state.phase!=2)chars_material_cache_scope(NULL,0);
        chars_material_depth_sort(house_is_door(house_types[p->type].type) ? forward:NULL);
        /* Closed objects use the bind hierarchy; animated fragments retain
           their original per-node scale keys, including the final zeros. */
        if(o->state.phase)chars_draw_material_pass_clipped(&h->models,ci,root,0,o->state.frame,pass,planes);
        else chars_draw_material_bind_clipped(&h->models,ci,root,pass,planes);
    }
    chars_material_cache_scope(NULL,0);
    chars_material_fast_scope(0);
    chars_material_depth_sort(NULL);chars_world_frustum(NULL);chars_scene_lighting(NULL,NULL);
}