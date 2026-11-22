/* The detailed paint stays at its authored placement. Correct just the
   silhouette of the four coarse models after the JVO authenticates all
   geometry. The GPU keeps the original UV, color, indices and draw count. */
static void graffiti_backing_bounds(Stage *s,unsigned oi,unsigned bi)
{
    JgsObj *o=s->obj+oi;const JgsBatch *b=s->batch+bi;
    const JgsVert *v=stage_batch_vertices(s,b);
    StageBox *boxes=(void *)(visibility_arena+sizeof(StageVisibilityHeader));
    StageBatchBound *bound=s->batch_bounds ? s->batch_bounds+bi:NULL;
    for(unsigned i=0;i<b->n_vert;i++) {
        const float p[3]={v[i].x,v[i].y,v[i].z};
        float od2=0.f,bd2=0.f;
        for(unsigned k=0;k<3;k++) {
            float d=p[k]-(&o->cx)[k];od2+=d*d;
            d=fabsf(p[k]-boxes[oi].center[k]);
            if(d>boxes[oi].extent[k])boxes[oi].extent[k]=d+.002f;
            if(bound) {
                d=p[k]-(&bound->cx)[k];bd2+=d*d;
                if(visibility_batch_extents && bi<visibility_batch_count && fabsf(d)>visibility_batch_extents[bi][k])
                    visibility_batch_extents[bi][k]=fabsf(d)+.002f;
            }
        }
        if(od2>o->r*o->r)o->r=sqrtf(od2)+.002f;
        if(bound && bd2>bound->r*bound->r)bound->r=sqrtf(bd2)+.002f;
    }
}

int stage_apply_graffiti_backings(Stage *s)
{
    if(!s || source_render.owner!=s || visibility_owner!=s->base)return 0;
    if(source_render.graffiti_repaired)return 2;
    unsigned stage=source_render.h->stage;
    const StageVisibilityHeader *visibility=(const void *)visibility_arena;
    if(!((stage==1 && visibility->key==0x9a04d69cu) ||
         (stage==3 && visibility->key==0xc316e3f8u)))return 0;
    unsigned first=stage==1 ? 927:236,second=stage==1 ? 942:251;
    if(stage_graffiti_lod_slot(stage,source_render.h->key,first)!=0 ||
       stage_graffiti_lod_slot(stage,source_render.h->key,second)!=1)return 0;
    unsigned objects[2]={stage==1 ? 1838u:1908u,stage==1 ? 1867u:1923u};
    unsigned batches[2]={stage==1 ? 4422u:3197u,stage==1 ? 4501u:3212u};
    for(unsigned i=0;i<2;i++) {
        /* These short batches use no clip subgroups in the verified banks.
           A changed grouping scheme retains the safe detailed appearance. */
        if(s->clip_groups && s->clip_groups[batches[i]]!=~0u)return 0;
    }
    gfx_wait_idle();
    if(stage==1) {
        /* The crossing surfaces are sloping road edges below vertical
           artwork. A 1.5-unit vertical inset clears their actual projected
           overlap without moving the graffiti or translating a wall. */
        static const unsigned char corners[2][4]={{4,5,7,0},{10,12,13,14}};
        for(unsigned i=0;i<2;i++) {
            JgsVert *v=(void *)stage_batch_vertices(s,s->batch+batches[i]);
            for(unsigned k=0;k<3+i;k++)v[corners[i][k]].y-=1.5f;
        }
    } else {
        /* Both floors of the shop reuse their matching detailed shell
           corners. The stairwell keeps its authored height and follows
           only the XZ outline of the detailed landing. Repeated bindings
           keep the original texture/smoothing seams welded. */
        static const unsigned char shop[]={28,34,25,36,38,25,34,26,27,36,28,67,24,69,26,38,
                                           107,96,93,103,107,95,27,93,27,94,99,95,99,96,103};
        static const unsigned char landing[][2]={{0,37},{3,37},{5,37},{7,37},{10,37},{14,37},
                                                 {1,34},{2,34},{4,34},{6,32},{12,32}};
        JgsVert *v=(void *)stage_batch_vertices(s,s->batch+3197);
        const JgsVert *near=stage_batch_vertices(s,s->batch+1029);
        for(unsigned i=0;i<sizeof shop;i++)memcpy(&v[i].x,&near[shop[i]].x,3*sizeof(float));
        v=(void *)stage_batch_vertices(s,s->batch+3212);
        near=stage_batch_vertices(s,s->batch+1103);
        for(unsigned i=0;i<sizeof landing/sizeof *landing;i++) {
            v[landing[i][0]].x=near[landing[i][1]].x;
            v[landing[i][0]].z=near[landing[i][1]].z;
        }
    }
    for(unsigned i=0;i<2;i++)graffiti_backing_bounds(s,objects[i],batches[i]);
    StageRenderRecord *records=(void *)source_render.record;
    records[first-1].lod2=source_render.graffiti_lod2[0];
    records[second-1].lod2=source_render.graffiti_lod2[1];
    source_render.graffiti_repaired=1;
    stage_frustum_forget();point_cache_clear(s);stage_prepared_forget();
    visibility_selection.valid=0;sceKernelDcacheWritebackAll();
    return 2;
}
