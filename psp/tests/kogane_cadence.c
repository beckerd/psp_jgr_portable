#define JGR_PREPARED_FIXTURE_NO_MAIN 1
#include "kogane_prepared.c"
static void cadence_contract(void)
{
    PropCadence c[2]={{0}};unsigned updates[2]={0},holds[2]={0};
    for(unsigned frame=1;frame<=120;frame++)for(unsigned owner=0;owner<2;owner++) {
        unsigned before=c[owner].refreshed;
        int fresh=prop_cadence_refresh(c+owner,frame,owner,0,1);updates[owner]+=fresh;holds[owner]+=!fresh;
        assert(frame-c[owner].refreshed<=1);
        if(!fresh)assert(c[owner].refreshed==before);
        assert(!prop_cadence_refresh(c+owner,frame,owner,0,1)); /* Both passes agree. */
        if(frame>1)assert(fresh==!((frame+owner)&1));
    }
    assert(updates[0]==61 && updates[1]==60 && holds[0]==59 && holds[1]==60);
    assert(prop_cadence_refresh(c,124,0,0,1)); /* Came back into view. */
    assert(prop_cadence_refresh(c,125,0,1,1)); /* LOD/light/mirror/phase changed. */
    assert(prop_cadence_refresh(c,127,0,0,0)); /* Exact reference mode. */
    c[0]=(PropCadence){.selected=~0u,.refreshed=~0u,.valid=1};
    assert(prop_cadence_refresh(c,1,0,0,1));
    printf("cadence contract: 120 visual frames per owner, updates %u/%u, holds %u/%u, max age one; reset/reentry/wrap checked\n",updates[0],updates[1],holds[0],holds[1]);
}
static void reduced_work(KoganeHouse *h)
{
    unsigned selected=HOUSE_COUNT;
    for(unsigned i=0;i<HOUSE_COUNT;i++)if(house_placements[i].type==1){selected=i;break;}
    assert(selected<HOUSE_COUNT);
    const HousePlacement *placement=house_placements+selected;
    float eye[3]={placement->position[0],placement->position[1]+20,placement->position[2]-60};
    const float forward[3]={0,0,1};
    const float planes[6][4]={{1,0,0,10000},{-1,0,0,10000},{0,1,0,10000},{0,-1,0,10000},{0,0,1,10000},{0,0,-1,10000}};
    unsigned vertices[2][2],queued[2][2],waits=delays;
    for(unsigned me=0;me<2;me++)for(unsigned cadence=0;cadence<2;cadence++) {
        online=me;house_cadence_enabled=cadence;forget_material_cache(&h->models);forget_preparation(&h->models);
        h->draw_valid=0;
        for(unsigned i=0;i<HOUSE_COUNT;i++){h->objects[i].active=i==selected;h->objects[i].cadence.valid=0;}
        unsigned before_vertices=cpu_skin_vertices,before_queued=prop_me_work[0];
        for(unsigned frame=0;frame<120;frame++) {
            HouseObject *o=h->objects+selected;
            o->state=(HouseState){.phase=1,.frame=frame%house_types[placement->type].frames,.mirror=1};
            chars_frame_begin();kogane_house_prefetch(h,eye,forward,planes,NULL,NULL);drain();
            for(unsigned pass=0;pass<2;pass++)kogane_house_draw(h,eye,forward,planes,NULL,NULL,pass);
            chars_frame_end();for(unsigned i=0;i<2;i++)prop_me_poll(prop_me_slots+i);
        }
        vertices[me][cadence]=cpu_skin_vertices-before_vertices;queued[me][cadence]=prop_me_work[0]-before_queued;
    }
    assert(vertices[0][1]*100<vertices[0][0]*55 && !queued[0][0] && !queued[0][1]);
    assert(queued[1][1]*100<queued[1][0]*55 && !vertices[1][0] && !vertices[1][1] && delays==waits);
    printf("120-frame moving prop work: CPU fallback vertices %u -> %u; ME jobs %u -> %u; no render waits\n",vertices[0][0],vertices[0][1],queued[1][0],queued[1][1]);
    online=house_cadence_enabled=1;
}
int main(int argc,char **argv)
{
    cadence_contract();
    if(argc==1){puts("Kogane cadence checks passed (real assets not supplied)");return 0;}assert(argc==4);
    KoganeHouse *h=calloc(1,sizeof *h);assert(h);load(&h->models,argv[1]);
    prepare_render_bounds(&h->models);prepare_batch_owners(&h->models);assert(chars_merge_material_batches(&h->models));
    chars_set_pose_sine(player_fsca_sin);chars_static_props_mode(1);assert(chars_material_prefetch_open(&h->models));
    read_part(argv[2],128,&house_lod_distance2,sizeof house_lod_distance2);
    read_part(argv[2],144,house_types,sizeof house_types);read_part(argv[2],336,house_boxes,sizeof house_boxes);
    read_part(argv[2],1424,house_placements,sizeof house_placements);read_part(argv[2],2832,house_lights,sizeof house_lights);
    for(unsigned i=0;i<HOUSE_COUNT;i++) {
        HouseObject *o=h->objects+i;const HousePlacement *p=house_placements+i;m_ident(o->root);
        source_trs_apply(p->position,p->angles,(float[3]){1,1,1},o->root,player_fsca_sin);
        for(unsigned lod=0;lod<2;lod++)chars_bind_bound_prepare(&h->models,p->type*2+lod,o->root,o->bind_bound+lod);
    }
    unsigned waits=delays,compared=0,held=0;
    for(unsigned frame=0;frame<360;frame++) {
        float eye[3]={-69.62f,178.f,386.90f},planes[6][4],forward[3];
        float yaw=atan2f(-.9957f,.0097f)+frame*.031f,pitch=-.092f;
        eye[0]+=sinf(frame*.13f)*250;eye[1]+=cosf(frame*.17f)*100;eye[2]+=sinf(frame*.23f)*250;
        view_planes(eye,yaw,pitch,planes,forward);activate(h,argv[3],frame<120 ? 33:frame%114);
        if(frame<80)for(unsigned i=0;i<HOUSE_COUNT;i++)h->objects[i].active=1;
        HouseState live[HOUSE_COUNT];
        for(unsigned i=0;i<HOUSE_COUNT;i++) {
            HouseObject *o=h->objects+i;unsigned frames=house_types[house_placements[i].type].frames;
            unsigned f=frame%120;live[i]=(HouseState){.mirror=1};
            if(f>=5 && f<90){live[i].phase=f<60 ? 1:3;live[i].frame=(f*2+i)%(frames ? frames:1);}
            if(f>=90 && f<100){live[i].phase=2;live[i].frame=frames-1;}
            if(f>=40 && f<55)live[i].mirror=-1;
            live[i].contact=i%2;live[i].direction[0]=frame*.3f;o->state=live[i];
            if(frame==180)o->cadence.valid=0;
        }
        chars_frame_begin();unsigned epoch=chars_frame_serial(),before=h->frame_preparations;
        chars_material_cache_mode(1);chars_material_fast_mode(1);
        kogane_house_prefetch(h,eye,forward,planes,NULL,NULL);
        if(frame%3)drain(); /* Some jobs miss this draw; none may block. */
        for(unsigned i=0;i<h->draw_count;i++) {
            HouseObject *o=h->objects+h->draw_order[i];unsigned index=h->draw_order[i];
            assert(epoch-o->cadence.refreshed<=1);
            if(epoch!=o->cadence.refreshed && o->render_frame!=live[index].frame)held++;
            assert(!memcmp(&o->state,live+index,sizeof o->state));
        }
        /* CPU reference draws the intentionally selected visual pose, while
           retaining this frame's camera, LOD, sector light and draw order. */
        for(unsigned i=0;i<HOUSE_COUNT;i++) {
            HouseObject *o=h->objects+i;
            if(o->cadence.selected==epoch && o->cadence.valid) {
                o->state.phase=o->render_phase;o->state.frame=o->render_frame;o->state.mirror=o->render_mirror;
            }
        }
        record_reset();chars_material_cache_mode(0);chars_material_fast_mode(0);
        for(unsigned pass=0;pass<2;pass++)kogane_house_draw_reference(h,eye,forward,planes,NULL,NULL,pass);
        uint64_t expected=draw_hash;
        for(unsigned i=0;i<HOUSE_COUNT;i++)h->objects[i].state=live[i];
        record_reset();chars_material_cache_mode(1);chars_material_fast_mode(1);
        for(unsigned pass=0;pass<2;pass++)kogane_house_draw(h,eye,forward,planes,NULL,NULL,pass);
        if(draw_hash!=expected){fprintf(stderr,"cadence scene mismatch frame=%u\n",frame);abort();}
        assert(h->frame_preparations==before+1 && delays==waits);
        for(unsigned i=0;i<HOUSE_COUNT;i++)assert(!memcmp(&h->objects[i].state,live+i,sizeof live[i]));
        chars_frame_end();drain();for(unsigned i=0;i<2;i++)prop_me_poll(prop_me_slots+i);compared++;
    }
    assert(held && h->visual_held && h->frame_preparations==360);
    printf("Kogane cadence checks passed: %u exact selected-pose/current-camera scenes, %u held visible poses, %u shared preparations for three consumers, unchanged gameplay state, zero render waits\n",compared,held,h->frame_preparations);
    reduced_work(h);
    Chars *c=&h->models;forget_packets(c);forget_preparation(c);owner_storage_bytes-=c->batch_owner_bytes;
    free(c->batch_owner_offsets);free(c->render_radius);free(c->base);free(h);return 0;
}
