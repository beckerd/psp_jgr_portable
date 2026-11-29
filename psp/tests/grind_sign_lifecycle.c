/* Source-sector membership, task lifetime and asynchronous retirement using
   the actual sign bank and prepared renderer, under ASan/UBSan. */
#define JGR_GRIND_COMPONENTS_NO_MAIN 1
#include "grind_components.c"
#include "grind_static_prepare.inc"
int col_surface_remove(Collision *c,int handle){(void)c;(void)handle;return 1;}
void audio_world_stop(unsigned token){(void)token;}
static uint32_t source_members(const GrindProps *h,const Zones *z,int sector)
{
    uint32_t mask=0;
    for(unsigned i=0;i<31;i++)if(zone_neighbour(z,sector,h->sign_places[i].sector))mask|=1u<<i;
    return mask;
}
/* Replay the two distinct lists in 0f5798, using the old explicit list
   for retirement and the new sector-plus-neighbours for creation. */
static uint32_t source_transition(const GrindProps *h,const Zones *z,int old,int next,uint32_t active)
{
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        int which=h->sign_places[i].sector;
        int now=zone_neighbour(z,next,which);
        if(now && (old<0 || !zone_neighbour(z,old,which)))active|=1u<<i;
        if(!now && old>=0)for(int j=0;j<z->nnb[old];j++)
            if(z->nb[old][j]==which)active&=~(1u<<i);
    }
    return active;
}
static void check_list(const GrindProps *h,uint32_t expected)
{
    if(h->sign_active!=expected)fprintf(stderr,"Grind sector %d signs %08x expected %08x\n",h->sign_sector,h->sign_active,expected);
    assert(h->sign_active==expected);unsigned count=0;
    for(unsigned i=0;i<31;i++)if(expected&(1u<<i))assert(count<h->sign_count && h->sign_list[count++]==i);
    assert(count==h->sign_count);
}
/* Native S6M01 task snapshots during a moving camera crossing. The skater
   also crosses independently with a stationary eye on the repeated legs. */
static void check_camera_crossings(GrindProps *h,const Zones *z,const char *file)
{
    FILE *f=fopen(file,"rb");assert(f);uint32_t header[3];
    assert(fread(header,sizeof *header,3,f)==3 && header[1]==1 && header[2]==33);
    uint32_t placements[33][6];assert(fread(placements,sizeof *placements,33,f)==33);fclose(f);
    const struct {int zone;uint32_t signs;uint64_t placed;} stops[]={
        {10,0x6deb17bf,0xfcffffff},{10,0x6deb17bf,0xfcffffff},
        {55,0x7fffffff,0x1ffffffffull},{55,0x7fffffff,0x1ffffffffull},
        {10,0x6deb17bf,0xfcffffff},{55,0x7fffffff,0x1ffffffffull},
        {57,0x7fff1f7d,0x1ffffffffull},{58,0x7dff6f5d,0x1ffffffffull},{58,0x7dff6f5d,0x1ffffffffull},
        {57,0x7fff1f7d,0x1ffffffffull},{55,0x7fffffff,0x1ffffffffull},{10,0x6deb17bf,0xfcffffff}
    };
    h->sign_sector=-1;
    for(unsigned n=0;n<sizeof stops/sizeof *stops;n++){
        int old=h->sign_sector;
        assert(grind_props_sector(h,z,stops[n].zone)==(old!=stops[n].zone));
        check_list(h,stops[n].signs);
        uint64_t placed=0;const unsigned char *resident=grind_props_residents(h);
        for(unsigned i=0;i<33;i++)if(resident[placements[i][0]])placed|=1ull<<i;
        assert(placed==stops[n].placed);
    }
}
static void check_draw(GrindProps *h,unsigned mode,unsigned tick)
{
    GrindSignClock expected[20];memcpy(expected,h->sign_clocks,sizeof expected);
    for(unsigned i=0;i<31;i++)if(h->sign_active&(1u<<i)){
        const GrindSignType *t=h->sign_types+h->sign_places[i].type;
        if(t->keys)grind_sign_uv_step(expected+h->sign_places[i].type,t,h->sign_keys+t->first_key);
    }
    draw(h,mode,tick);assert(!memcmp(expected,h->sign_clocks,sizeof expected));
}
static void check_camera_selection(GrindProps *h,const Zones *zones)
{
    unsigned near=0,far=0,scrolling=0,rejected=0;
    for(int sector=0;sector<zones->nzones;sector++){
        h->sign_sector=-1;grind_props_sector(h,zones,sector);
        for(unsigned a=0;a<h->sign_count;a++){
            const float *focus=h->sign_places[h->sign_list[a]].pos;
            ObjectView medium={.valid=1,.cx=focus[0],.cz=focus[2],.radius2=400.f*400.f};
            ObjectView large={.valid=1,.cx=focus[0],.cz=focus[2],.radius2=650.f*650.f};
            /* The camera moves at a fixed simulation tick, crossing the LOD
               boundary along Y. Both camera circles remain fixed in XZ. */
            for(int step=-1;step<=1;step++){
                float eye[3]={focus[0],focus[1]+250.f+step,focus[2]};
                GrindPropsView view;grind_props_prepare_view(&view,h,eye,NULL,NULL,&medium,&large);
                unsigned n=0;
                for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
                    const GrindSignPlacement *p=h->sign_places+i;
                    if(!zone_neighbour(zones,sector,p->sector))continue;
                    const GrindSignType *t=h->sign_types+p->type;
                    if(!object_circle_visible(t->keys?&medium:&large,p->pos[0],p->pos[1],p->pos[2])){
                        rejected++;continue;
                    }
                    const float dx=eye[0]-p->pos[0],dy=eye[1]-p->pos[1],dz=eye[2]-p->pos[2];
                    int distant=!t->keys && dx*dx+dy*dy+dz*dz>=250.f*250.f;
                    assert(n<view.sign_count && view.signs[n].placement==i);
                    unsigned model=distant?t->far_model:t->near_model;
                    unsigned frame=0;
                    if(!t->keys && h->ticks>h->signs[i].born){
                        const JgcChar *ch=h->sign_models.chars+model;
                        unsigned frames=h->sign_models.motions[ch->motion0].nframes;
                        if(frames)frame=(h->ticks-h->signs[i].born)%frames;
                    }
                    assert(view.signs[n].model==model && view.signs[n].frame==frame);n++;
                    if(t->keys)scrolling++;else if(distant)far++;else near++;
                }
                assert(n==view.sign_count);
            }
        }
    }
    assert(near && far && scrolling && rejected);
}
static unsigned node_triangles(const Chars *c,const JgcBone *bone)
{
    unsigned faces=0;
    for(unsigned j=0;j<bone->nbatch;j++)faces+=c->batch[bone->batch0+j].n_idx/3;
    return faces;
}
static void check_uv_depth(GrindProps *h,const char *model_file)
{
    grind_uv_centers(h);
    float clip[16]={0};unsigned placements=0,meshes=0;
    for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
        GrindSign *s=h->signs+i;
        if(!h->sign_types[h->sign_places[i].type].keys){assert(!s->meshes);continue;}
        placements++;meshes+=__builtin_popcount((unsigned)s->meshes);
        clip[15]=500.f;assert(grind_uv_hidden(h,s,clip)==0);
        clip[15]=nextafterf(500.f,INFINITY);assert(grind_uv_hidden(h,s,clip)==s->meshes);
    }
    assert(placements==8 && meshes==57);
    /* The English red neon has five source mesh nodes. From the sector-17
       rooftop, the lettering and backing on the far side alone exceed 500. */
    const float eye[3]={-305,347.15f,475};
    const float forward[3]={-.173523679f,.57538867f,.799260557f};
    memcpy(clip+12,forward,sizeof forward);
    clip[15]=-(eye[0]*forward[0]+eye[1]*forward[1]+eye[2]*forward[2]);
    assert(grind_uv_hidden(h,h->signs+11,clip)==((1u<<2)|(1u<<5)));
    h->sign_list[0]=11;h->sign_count=1;
    ObjectView circle={.valid=1,.radius2=1e12f};
    GrindPropsView view;grind_props_prepare_view(&view,h,eye,NULL,clip,&circle,&circle);
    assert(view.sign_count==1 && view.signs[0].model!=UINT8_MAX &&
           view.signs[0].hidden_meshes==((1u<<2)|(1u<<5)));
    memset(clip,0,sizeof clip);clip[15]=501.f;
    grind_props_prepare_view(&view,h,eye,NULL,clip,&circle,&circle);
    assert(view.sign_count==1 && view.signs[0].model==UINT8_MAX);
    const unsigned type=h->sign_places[11].type;GrindSignClock expected=h->sign_clocks[type];
    grind_sign_uv_step(&expected,h->sign_types+type,h->sign_keys+h->sign_types[type].first_key);
    for(int pass=0;pass<2;pass++)grind_props_draw(&view,pass,1);
    assert(!memcmp(&expected,h->sign_clocks+type,sizeof expected));
    memset(h->sign_clocks,0,sizeof h->sign_clocks);

    Chars original=h->sign_models;h->sign_models=(Chars){0};
    Chars *merged=&h->sign_models;load(merged,model_file);
    assert(grind_sign_merge_batches(h)>0);
    for(unsigned i=0;i<GRIND_SIGN_TYPES;i++){
        const GrindSignType *t=h->sign_types+i;
        if(!t->keys)continue;
        const JgcChar *ch=merged->chars+t->near_model;
        for(unsigned b=ch->bone0;b<ch->bone0+ch->nbones;b++)
            assert(node_triangles(merged,merged->bones+b)==node_triangles(&original,original.bones+b));
    }
    const unsigned model=h->sign_types[type].near_model;
    const JgcChar *ch=merged->chars+model;
    /* Hide all five sign meshes except its near two-triangle lettering.
       This catches merges that reparent every strip to the root. */
    chars_frame_begin();record_reset();merged->drawn_tris=0;
    unsigned hidden=h->signs[11].meshes&~(1u<<1);
    for(int pass=0;pass<2;pass++)
        chars_draw_material_bind_meshes_clipped(merged,model,h->signs[11].root,pass,NULL,hidden);
    chars_frame_end();
    assert(merged->drawn_tris==node_triangles(&original,original.bones+ch->bone0+1));
    forget_packets(merged);forget_preparation(merged);free(merged->batch_owner_offsets);free(merged->base);
    h->sign_models=original;
}
int main(int argc,char **argv)
{
    assert(argc==6);GrindProps *h=calloc(1,sizeof *h);assert(h);load(&h->sign_models,argv[1]);
    Zones real={0};assert(!zones_load(&real,argv[3]) && real.nzones==81);
    char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);char *slash=strrchr(dir,'/');assert(slash);*slash=0;
    assert(!chdir(dir) && !grind_signs_load(h));grind_signs_restore_light_rgb(h);
    for(unsigned i=0;i<13;i++){grind_lights[i].source_flags=8;grind_lights[i].period=17;}
    unsigned masks[GRIND_SIGN_SECTORS][4];FILE *city=fopen(argv[5],"rb");assert(city);
    assert(!fseek(city,32,SEEK_SET) && fread(masks,sizeof *masks,GRIND_SIGN_SECTORS,city)==GRIND_SIGN_SECTORS);fclose(city);
    grind_props_bind_sector_masks(h,&masks[0][0]);
    check_camera_crossings(h,&real,argv[4]);
    grind_props_bind_sector_masks(h,NULL);
    check_uv_depth(h,argv[1]);
    grind_signs_simple_displays(h);
    h->sign_sector=-1;h->ticks=100;unsigned transitions=0;int previous=-1;uint32_t expected=0;
    for(int from=0;from<81;from++)for(int to=0;to<81;to++){
        expected=source_transition(h,&real,previous,from,expected);
        grind_props_sector(h,&real,from);check_list(h,expected);uint32_t old=h->sign_active;unsigned born[31];
        for(unsigned i=0;i<31;i++)born[i]=h->signs[i].born;
        expected=source_transition(h,&real,from,to,expected);previous=to;
        h->ticks+=5;grind_props_sector(h,&real,to);check_list(h,expected);
        for(unsigned i=0;i<31;i++)if(h->sign_active&(1u<<i)){
            if(old&(1u<<i))assert(h->signs[i].born==born[i]);
            else{
                assert(h->signs[i].born==h->ticks+1);
                assert(!grind_sign_frame(h->signs+i,h->ticks,97));
                assert(!grind_sign_frame(h->signs+i,h->ticks+1,97));
                assert(grind_sign_frame(h->signs+i,h->ticks+2,97)==1);
                assert(!grind_sign_frame(h->signs+i,h->ticks+98,97));
            }
        }
        uint32_t mask=h->sign_active;grind_props_sector(h,&real,-1);grind_props_sector(h,&real,81);grind_props_sector(h,NULL,0);
        assert(h->sign_active==mask && h->sign_sector==to);transitions++;
    }
    h->sign_sector=-1;grind_props_sector(h,&real,41);check_list(h,source_members(h,&real,41));assert(h->sign_count==18);
    h->sign_sector=-1;grind_props_sector(h,&real,64);assert(h->sign_count==28);
    check_camera_selection(h,&real);
    /* Small independent source lists exercise repeated UV type 17, current
       sector admission without self in its neighbour list, and no tasks. */
    Zones z={.nzones=81};int both[]={5,20};z.nb[0]=both;z.nnb[0]=2;int self[]={5};z.nb[5]=self;z.nnb[5]=1;
    h->sign_sector=-1;grind_props_sector(h,&z,0);assert(h->sign_count==2);
    for(unsigned i=0;i<2;i++)grind_placements[i].pos[0]=1e8f;
    online=0;unsigned tick=h->ticks;
    for(unsigned i=0;i<20;i++)check_draw(h,SAVINGS_NO_GRIND_LIFTS,++tick);
    GrindSignClock saved[20];memcpy(saved,h->sign_clocks,sizeof saved);
    /* A translucent-only traversal can draw from a freshly prepared view.
       Neither view preparation nor that traversal advances shared UVs. */
    {
        float eye[3]={0,100,0};
        ObjectView medium={.valid=1,.radius2=1e12f};
        GrindPropsView view;
        float before[GRIND_SIGN_PLACEMENTS][2];
        for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++){
            before[i][0]=h->signs[i].u;before[i][1]=h->signs[i].v;
        }
        chars_frame_begin();record_reset();
        grind_props_prepare_view(&view,h,eye,NULL,NULL,&medium,NULL);
        grind_props_draw(&view,1,1);chars_frame_end();
        assert(!memcmp(saved,h->sign_clocks,sizeof saved));
        for(unsigned i=0;i<GRIND_SIGN_PLACEMENTS;i++)
            assert(h->signs[i].u==before[i][0] && h->signs[i].v==before[i][1]);
    }
    grind_props_sector(h,&z,5);assert(h->sign_count==1 && !memcmp(saved,h->sign_clocks,sizeof saved));
    for(unsigned i=0;i<20;i++)check_draw(h,SAVINGS_NO_GRIND_LIFTS,++tick);
    grind_props_sector(h,&z,2);assert(!h->sign_count);memcpy(saved,h->sign_clocks,sizeof saved);
    unsigned vertices=cpu_skin_vertices,bones=preparation_profile.built_bones+preparation_profile.reused_bones;
    for(unsigned i=0;i<10;i++)check_draw(h,SAVINGS_NO_GRIND_LIFTS,++tick);
    assert(!draw_triangles && cpu_skin_vertices==vertices && preparation_profile.built_bones+preparation_profile.reused_bones==bones);
    assert(!memcmp(saved,h->sign_clocks,sizeof saved));
    grind_props_sector(h,&z,0);assert(!memcmp(saved,h->sign_clocks,sizeof saved));
    for(unsigned i=0;i<20;i++)check_draw(h,SAVINGS_NO_GRIND_LIFTS,++tick);
    /* Hide-sign diagnostics must advance only admitted UV placements too. */
    for(unsigned i=0;i<2;i++){m_ident(h->lift[i].root);h->lift[i].pose_frame=0;}
    /* Lifts are outside the valid medium view, so a model bank is unused. */
    for(unsigned i=0;i<20;i++)check_draw(h,SAVINGS_NO_GRIND_SIGNS,++tick);
    /* The prepared cache is independent of residency. Exercise a real ME
       ticket retiring before completion and rapid re-entry at frame zero. */
    forget_prop_me(&h->sign_models);forget_material_cache(&h->sign_models);
    char path[]="/tmp/jgr-lifecycle-XXXXXX";int fd=mkstemp(path);assert(fd>=0);close(fd);static_prepare(h,path);
    Chars *c=&h->sign_models;unsigned bytes=c->h->off_idx-c->h->off_verts;
    c->vertex_data=malloc(bytes);assert(c->vertex_data);memcpy(c->vertex_data,c->verts,bytes);c->verts=c->vertex_data;
    c->index_data=c->base+c->h->off_idx;c->motion_data=c->base+c->h->off_motions;c->texture_data=c->base+c->h->off_pix;
    h->sign_static=grind_static_load(c,path,grind_signs_binding(h));assert(h->sign_static);unlink(path);
    online=1;selected=SAVINGS_NORMAL;assert(chars_material_prefetch_open(c));unsigned waits=delays;
    const float eye[3]={0,100,0};
    for(int sector=0;sector<81;sector++){
        h->sign_sector=-1;grind_props_sector(h,&real,sector);h->ticks+=10;
        for(unsigned i=0;i<62;i++)if(h->sign_static->slots[i].count)h->sign_static->slots[i].frame=~0u;
        grind_props_early_prefetch(h,eye,NULL);
        for(unsigned j=0;j<2;j++)if(prop_me_slots[j].ticket && prop_me_slots[j].instance){
            const GrindStaticSlot *s=prop_me_slots[j].instance;unsigned placement=(unsigned)(s-h->sign_static->slots)/2;
            assert(placement<31 && (h->sign_active&(1u<<placement)));
        }
        h->sign_sector=-1;grind_props_sector(h,&z,2);assert(!h->sign_count);
        unsigned queued=sequence;grind_props_early_prefetch(h,eye,NULL);
        GrindPropsView empty;
        grind_props_prepare_view(&empty,h,eye,NULL,NULL,NULL,NULL);
        grind_props_prefetch(&empty);assert(sequence==queued);
        for(unsigned j=0;j<2;j++)if(prop_me_slots[j].ticket){assert(!prop_me_slots[j].instance && prop_me_slots[j].owner==c);}
        unsigned tickets[2]={prop_me_slots[0].ticket,prop_me_slots[1].ticket};
        h->sign_sector=-1;grind_props_sector(h,&real,sector);grind_props_early_prefetch(h,eye,NULL);
        for(unsigned j=0;j<2;j++)if(tickets[j])assert(prop_me_slots[j].ticket==tickets[j] && !prop_me_slots[j].instance);
        drain();grind_static_poll(c);
        for(unsigned j=0;j<2;j++)if(tickets[j])assert(!prop_me_slots[j].ticket && !prop_me_slots[j].ready);
        grind_props_early_prefetch(h,eye,NULL);drain();grind_static_poll(c);
        for(unsigned j=0;j<2;j++)if(prop_me_slots[j].ready)assert(prop_me_slots[j].job.frame==0);
        check_draw(h,SAVINGS_NO_GRIND_LIFTS,h->ticks);
    }
    assert(delays==waits);grind_props_reset(h);
    assert(!h->sign_count && !h->sign_active && h->sign_sector==-1 && !h->ticks && !h->hold_sign_active);
    for(unsigned i=0;i<60;i++)grind_props_animate_signs(h,1.f/60.f);
    assert(h->ticks==30);
    grind_props_animate_signs(h,0.f);
    assert(h->ticks==30 && h->lift[0].state.frame==0 && h->lift[1].state.frame==0);
    /* Scene 97 advances authored billboard poses through the narration.
       This clock has no rider and never drives the two lift state machines. */
    for(unsigned i=0;i<471;i++)grind_props_animate_signs(h,1.f/30.f);
    assert(h->ticks==501 && !h->lift[0].state.frame && !h->lift[1].state.frame);
    grind_props_animate_signs(h,1.f/60.f);
    grind_props_reset(h);
    grind_props_animate_signs(h,1.f/60.f);
    assert(!h->ticks);
    for(unsigned i=0;i<20;i++)assert(!memcmp(h->sign_clocks+i,&(GrindSignClock){0},sizeof(GrindSignClock)));
    grind_props_sector(h,&real,0);assert(h->sign_count);
    for(unsigned a=0;a<h->sign_count;a++)assert(h->signs[h->sign_list[a]].born==1);
    forget_prop_me(c);forget_material_cache(c);forget_packets(c);forget_preparation(c);
    free(c->geometry);grind_static_free(h->sign_static);free(c->base);free(h->sign_keys);free(h);zones_free(&real);
    printf("Grind lifecycle checks passed: %u sector pairs, exact 18/28 saved-view membership, independent motion reset, persistent shared UV, zero inactive geometry and nonblocking ME retirement/re-entry\n",transitions);
    return 0;
}
