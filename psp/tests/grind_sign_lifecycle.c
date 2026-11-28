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
static void check_list(const GrindProps *h,uint32_t expected)
{
    assert(h->sign_active==expected);unsigned count=0;
    for(unsigned i=0;i<31;i++)if(expected&(1u<<i))assert(count<h->sign_count && h->sign_list[count++]==i);
    assert(count==h->sign_count);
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
        grind_props_sector(h,zones,sector);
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
int main(int argc,char **argv)
{
    assert(argc==4);GrindProps *h=calloc(1,sizeof *h);assert(h);load(&h->sign_models,argv[1]);
    Zones real={0};assert(!zones_load(&real,argv[3]) && real.nzones==81);
    char dir[4096];snprintf(dir,sizeof dir,"%s",argv[2]);char *slash=strrchr(dir,'/');assert(slash);*slash=0;
    assert(!chdir(dir) && !load_legacy_gsp_signs(h));grind_signs_restore_light_rgb(h);
    h->sign_sector=-1;h->ticks=100;unsigned transitions=0;
    for(int from=0;from<81;from++)for(int to=0;to<81;to++){
        grind_props_sector(h,&real,from);uint32_t old=h->sign_active;unsigned born[31];
        for(unsigned i=0;i<31;i++)born[i]=h->signs[i].born;
        h->ticks+=5;grind_props_sector(h,&real,to);check_list(h,source_members(h,&real,to));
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
    grind_props_sector(h,&real,41);assert(h->sign_count==18);
    grind_props_sector(h,&real,64);assert(h->sign_count==28);
    check_camera_selection(h,&real);
    /* Small independent source lists exercise repeated UV type 17, current
       sector admission without self in its neighbour list, and no tasks. */
    Zones z={.nzones=81};int both[]={5,20};z.nb[0]=both;z.nnb[0]=2;
    h->sign_sector=-1;grind_props_sector(h,&z,0);assert(h->sign_count==2);
    for(unsigned i=0;i<13;i++){grind_lights[i].source_flags=8;grind_lights[i].period=17;}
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
    for(unsigned i=0;i<20;i++)assert(!memcmp(h->sign_clocks+i,&(GrindSignClock){0},sizeof(GrindSignClock)));
    grind_props_sector(h,&real,0);assert(h->sign_count);
    for(unsigned a=0;a<h->sign_count;a++)assert(h->signs[h->sign_list[a]].born==1);
    forget_prop_me(c);forget_material_cache(c);forget_packets(c);forget_preparation(c);
    free(c->geometry);grind_static_free(h->sign_static);free(c->base);free(h->sign_keys);free(h);zones_free(&real);
    printf("Grind lifecycle checks passed: %u sector pairs, exact 18/28 saved-view membership, independent motion reset, persistent shared UV, zero inactive geometry and nonblocking ME retirement/re-entry\n",transitions);
    return 0;
}
