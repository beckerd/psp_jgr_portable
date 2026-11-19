#include <malloc.h>
static int fail_window_allocation=-1;
static void *window_memalign(size_t alignment,size_t bytes)
{
    if(fail_window_allocation>=0 && !fail_window_allocation--)return NULL;
    return memalign(alignment,bytes);
}
#define memalign window_memalign
#define JGR_TEST_TRIANGLE_STREAM 1
#define JGR_KOGANE_FIXTURE_NO_MAIN 1
#include "kogane_bounds.c"
static void release(Chars *c)
{
    forget_packets(c);forget_preparation(c);
    owner_storage_bytes-=c->batch_owner_bytes;free(c->batch_owner_offsets);
    free(c->render_radius);free(c->motion_radius);free(c->base);
}
static void check_merge_validation(void)
{
    Fixture f,before;Chars c={0};synthetic(&c,&f);
    f.h.n_chars=1;f.model[0].nbones=4;
    f.batch[2].idx_off=f.h.n_idx;before=f;
    assert(!chars_merge_material_batches(&c) && !memcmp(&f,&before,sizeof f));
    f.batch[2].idx_off=6;f.batch[2].flags=1;
    assert(chars_merge_material_batches(&c)==2); /* alpha gap, opaque order unchanged */
    assert(f.h.n_batches==2 && f.bone[0].nbatch==2 && !f.bone[1].nbatch);
    assert(f.batch[0].n_idx==9 && f.batch[1].n_idx==3 && f.batch[1].flags==1);
    assert(f.indices[6]==9 && f.indices[7]==10 && f.indices[8]==11);
    assert(f.indices[9]==0 && f.indices[10]==1 && f.indices[11]==2);
    forget_packets(&c);owner_storage_bytes-=c.batch_owner_bytes;free(c.batch_owner_offsets);
}
static void check_closed_windows(KoganeHouse *houses)
{
    unsigned vertices[2]={0},calls[2]={0};unsigned placements=0;
    fail_window_allocation=2;
    kogane_house_prepare_windows(houses+1);
    for(unsigned i=0;i<HOUSE_COUNT;i++)assert(!houses[1].objects[i].closed_window);
    houses[1].windows_prepared=0;fail_window_allocation=-1;
    kogane_house_prepare_windows(houses+1);
    for(unsigned i=0;i<HOUSE_COUNT;i++) {
        const HouseObject *o=houses[1].objects+i;
        if(house_types[house_placements[i].type].type==18){assert(o->closed_window);placements++;}
        else assert(!o->closed_window);
    }
    assert(placements==6);
    for(unsigned frame=0;frame<100;frame++) {
        float distance=frame<25 ? 135.f:frame<50 ? 82.f:frame<75 ? 42.f:240.f;
        float eye[3]={-295.f+sinf(frame*.16f)*18.f,282.f,588.8226f+distance},forward[3],planes[6][4];
        view_planes(eye,3.14159265f+cosf(frame*.13f)*.22f,-.04f,planes,forward);
        uint64_t expected=0;
        for(unsigned mode=0;mode<2;mode++) {
            KoganeHouse *h=houses+mode;h->sector=frame==48 ? 87:86;
            for(unsigned i=0;i<HOUSE_COUNT;i++) {
                HouseObject *o=h->objects+i;o->active=house_types[house_placements[i].type].type==18;
                o->state=(HouseState){.mirror=1};
                if(i==36 && frame>=50 && frame<80) {
                    o->state.phase=1;o->state.frame=frame-50;
                }
            }
            record_reset();chars_frame_begin();actual_draw_calls=0;unsigned before=cpu_skin_vertices;
            chars_static_props_mode(1);chars_material_cache_mode(mode);
            for(unsigned pass=0;pass<2;pass++)kogane_house_draw(h,eye,forward,planes,NULL,NULL,pass);
            if(mode && (frame==48 || (frame>=50 && frame<80))) {
                CharLight light=house_render_light(h);
                assert(!house_closed_window(h->objects+36,&light));
            }
            if(frame<25){vertices[mode]+=cpu_skin_vertices-before;calls[mode]+=actual_draw_calls;}
            if(!mode)expected=draw_hash;
            else if(expected!=draw_hash){fprintf(stderr,"window mismatch frame=%u\n",frame);abort();}
            chars_frame_end();
        }
    }
    printf("100 camera/light/breaking views of all six windows equivalent, near CPU-skinned vertices %u -> %u, draws %u -> %u\n",
        vertices[0],vertices[1],calls[0],calls[1]);
    assert(vertices[0] && vertices[1]<vertices[0]/100 && calls[1] && calls[1]<calls[0]);
}
static void check_scenes(Chars banks[2],const char *data,const char *zones)
{
    KoganeHouse *houses=calloc(2,sizeof *houses);assert(houses);
    read_part(data,128,&house_lod_distance2,sizeof house_lod_distance2);
    read_part(data,144,house_types,sizeof house_types);read_part(data,336,house_boxes,sizeof house_boxes);
    read_part(data,1424,house_placements,sizeof house_placements);read_part(data,2832,house_lights,sizeof house_lights);
    for(unsigned mode=0;mode<2;mode++) {
        houses[mode].models=banks[mode];
        for(unsigned i=0;i<HOUSE_COUNT;i++) {
            HouseObject *o=houses[mode].objects+i;const HousePlacement *p=house_placements+i;m_ident(o->root);
            source_trs_apply(p->position,p->angles,(float[3]){1,1,1},o->root,player_fsca_sin);
            for(unsigned lod=0;lod<2;lod++)chars_bind_bound_prepare(&houses[mode].models,p->type*2+lod,o->root,o->bind_bound+lod);
        }
    }
    check_closed_windows(houses);
    unsigned total[2]={0};
    for(unsigned frame=0;frame<240;frame++) {
        float eye[3]={-69.62f,178.f,386.90f},planes[6][4],forward[3];
        float yaw=atan2f(-.9957f,.0097f),pitch=-.092f;
        if(frame){eye[0]+=sinf(frame*.13f)*250;eye[1]+=cosf(frame*.17f)*100;eye[2]+=sinf(frame*.23f)*250;yaw+=frame*.063f;pitch+=sinf(frame*.051f)*.6f;}
        view_planes(eye,yaw,pitch,planes,forward);
        uint64_t expected=0;unsigned bones[2],calls[2];
        for(unsigned mode=0;mode<2;mode++) {
            KoganeHouse *h=houses+mode;activate(h,zones,frame<60 ? 26:frame%114);
            for(unsigned i=0;i<HOUSE_COUNT;i++) {
                HouseObject *o=h->objects+i;unsigned kind=house_placements[i].type;
                o->state=(HouseState){.mirror=1};
                if(frame>=80 && frame<180){o->state.phase=1+frame%3;o->state.frame=frame%house_types[kind].frames;o->state.mirror=frame&1 ? -1:1;}
            }
            record_reset();chars_frame_begin();actual_draw_calls=0;chars_static_props_mode(1);chars_prop_bounds_mode(1);
            unsigned start=preparation_profile.built_bones+preparation_profile.reused_bones;
            for(unsigned pass=0;pass<2;pass++) {
                if(mode)kogane_house_draw(h,eye,forward,planes,NULL,NULL,pass);
                else kogane_house_draw_reference(h,eye,forward,planes,NULL,NULL,pass);
            }
            bones[mode]=preparation_profile.built_bones+preparation_profile.reused_bones-start;
            calls[mode]=actual_draw_calls;total[mode]+=actual_draw_calls;
            chars_frame_end();if(!mode)expected=draw_hash;
            else if(draw_hash!=expected){fprintf(stderr,"scene stream mismatch frame=%u\n",frame);abort();}
        }
        if(!frame)printf("combined upper-area camera: draws=%u->%u bone visits=%u->%u\n",calls[0],calls[1],bones[0],bones[1]);
    }
    assert(total[1]<total[0]);printf("240 scene/cache/animation views equivalent: draws=%u->%u\n",total[0],total[1]);
    for(unsigned i=0;i<2;i++){forget_packets(&houses[i].models);forget_preparation(&houses[i].models);
        for(unsigned j=0;j<HOUSE_COUNT;j++)free(houses[i].objects[j].closed_window);}
    free(houses);
}
int main(int argc,char **argv)
{
    house_cadence_enabled=0;
    check_merge_validation();
    if(argc==1){puts("Kogane batching checks passed (real assets not supplied)");return 0;}assert(argc==4);
    Chars banks[2]={{0}};
    for(unsigned mode=0;mode<2;mode++){load(banks+mode,argv[1]);prepare_render_bounds(banks+mode);prepare_batch_owners(banks+mode);}
    /* One texture identity so byte comparisons measure state, not the two
       fixture allocations. The production bank retains its own textures. */
    banks[1].texture_data=banks[0].base+banks[0].h->off_pix;
    unsigned old=banks[1].h->n_batches,merged=chars_merge_material_pair(banks+1,3);
    assert(merged && banks[1].h->n_batches==old-merged);
    printf("Kogane batch directory: %u -> %u (opaque fragments retain owner IDs)\n",old,banks[1].h->n_batches);
    unsigned cases=0,calls[2]={0};
    const CharLight light={{-.2f,-.71f,-1},.95f,.47f,{0xffe6a478u,0},0};
    for(unsigned ci=0;ci<banks[0].h->n_chars;ci++) {
      const JgcChar *ch=banks[0].chars+ci;
      unsigned frames=ch->nmotions ? banks[0].motions[ch->motion0].nframes:1;
      for(unsigned frame=0;frame<=frames;frame++)for(unsigned view=0;view<3;view++) {
        uint64_t expected=0;
        for(unsigned mode=0;mode<2;mode++) {
            Chars *c=banks+mode;float root[16];m_ident(root);root[3]=17;root[7]=-20;root[11]=3;
            if(frame&1)root[10]=-1;
            float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
            if(view==2){planes[0][3]=-15+frame*.3f;planes[3][3]=frame*.7f;}
            record_reset();chars_frame_begin();actual_draw_calls=0;
            chars_scene_lighting(&light,NULL);chars_world_frustum(view ? planes:NULL);
            chars_material_depth_sort(house_is_door((int[]){4,5,17,18,58,76,85,86,87}[ci/2]) ? (float[3]){.31f,-.18f,1}:NULL);
            for(unsigned pass=0;pass<2;pass++) {
                if(frame==frames)chars_draw_material_bind_clipped(c,ci,root,pass,view ? planes:NULL);
                else chars_draw_material_pass_clipped(c,ci,root,0,frame,pass,view ? planes:NULL);
            }
            chars_material_depth_sort(NULL);chars_scene_lighting(NULL,NULL);chars_world_frustum(NULL);chars_frame_end();
            calls[mode]+=actual_draw_calls;
            if(!mode)expected=draw_hash;
            else if(draw_hash!=expected){fprintf(stderr,"batch stream mismatch ci=%u frame=%u view=%u\n",ci,frame,view);abort();}
        }
        cases++;
      }
    }
    assert(calls[1]<calls[0]);
    printf("Kogane batching checks passed: %u model/frame/view cases; identical ordered triangles, UVs, lighting and material state; draws %u -> %u\n",cases,calls[0],calls[1]);
    check_scenes(banks,argv[2],argv[3]);
    release(banks);release(banks+1);return 0;
}
