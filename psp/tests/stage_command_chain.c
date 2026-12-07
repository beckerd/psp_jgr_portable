#define CITY_MESH_TEST_NO_MAIN 1
#define STAGE_COMMAND_TEST_CAPTURE 1
#include "stage_screen_cached.c"
#if JGR_FPS_LOGGING
static unsigned geometry[FPS_GEOMETRY_GROUPS];
void fps_profile_geometry(unsigned group,unsigned triangles){geometry[group]=triangles;}
static void check_geometry(const Stage *s)
{
    assert(geometry[FPS_GEOMETRY_CITY_NEAR]+geometry[FPS_GEOMETRY_CITY_FAR]==draw_triangles);
    assert(draw_triangles==(unsigned)s->drawn_tris && !geometry[FPS_GEOMETRY_CITY_UNCLASSIFIED]);
}
#endif
static void check_roof_depth_state(const Stage *s)
{
    const JgsBatch *roof=&s->batch[s->obj[227].first_batch+1];
    const JgsBatch *siding=roof+1;
    assert(roof->tex==80 && siding->tex==207);
    for(int cullmode=0;cullmode<=2;cullmode++) {
        int winding=cullmode==2 ? GU_CCW:GU_CW;
        stage_prepared.cullmode=cullmode;
        sceGuFrontFace(winding);
        for(int ends_pass=0;ends_pass<=1;ends_pass++) {
            unsigned bias=0;
            stage_decal_apply(s,roof,&bias);
            assert(gu.frontface==GU_CCW && gu_depthoffset==8 && gu.depthmask==GU_TRUE);
            if(ends_pass)stage_decal_end(bias);
            else stage_decal_apply(s,siding,&bias);
            assert(gu.frontface==winding && !gu_depthoffset && gu.depthmask==GU_FALSE);
        }
    }
}
static void check_roof_overlap(const Stage *s)
{
    stage_reset_masks(s);
    stage_prepared.owner=s;
    stage_prepared.ready=1;
    for(unsigned far=0;far<2;far++) {
        unsigned blocker=far ? WAREHOUSE_FAR:WAREHOUSE_NEAR;
        unsigned end_wall=far ? WAREHOUSE_FAR_END:WAREHOUSE_NEAR_END;
        assert(end_wall<stage_prepared.batch_capacity);
        stage_prepared.masks[blocker]=0;
        for(unsigned lod=0;lod<2;lod++) {
            unsigned roof=lod ? ROOF_FAR_BATCH:ROOF_NEAR_BATCH;
            assert(!stage_exposed_roof(s,roof));
            stage_batch_masks()[end_wall]=0;
            const JgsVert *clipped=stage_exposed_roof(s,roof);
            const JgsVert *wall=stage_batch_vertices(s,&s->batch[end_wall]);
            const JgsVert *original=stage_batch_vertices(s,&s->batch[roof]);
            assert(clipped && original[0].x<clipped[0].x && clipped[0].x==wall[0].x);
            assert(clipped[1].x==original[1].x);
            stage_batch_masks()[end_wall]=-1;
        }
        stage_prepared.masks[blocker]=-1;
        stage_batch_masks()[end_wall]=0;
        assert(!stage_exposed_roof(s,ROOF_NEAR_BATCH));
    }
    stage_prepared_forget();
}
static void check_kogane_batch_light(Stage *s)
{
    assert(stage_has_kogane_light(s));
    stage_city_light(0x808080,0x303030);
    stage_begin_city_light(s);
    assert(city_light_active && gu.enabled[GU_LIGHTING]);
    unsigned found[2]={0},ids[2]={0};
    for(unsigned i=0;i<command_count && !(found[0] && found[1]);i++){
        StageDrawEntry entry={i,0,STAGE_DRAW_OBJECT};
        if(stage_chain_eligible(s,&entry)){
            int lit=stage_kogane_batch_lit(i);
            if(lit && stage_kogane_diffuse(s,i)!=0xffffff)continue;
            ids[lit]=i;found[lit]=1;
        }
    }
    assert(found[0] && found[1]);
    StageChainCache *cache=&city_chain_cache;
    const unsigned rail=784,sequence[]={ids[0],ids[1],rail,ids[1]};
    assert(stage_kogane_diffuse(s,rail)==0xab7000);
    cache->count=12;
    for(unsigned i=0;i<cache->count;i++)cache->snapshot[i]=(StageDrawEntry){sequence[i/3],0,STAGE_DRAW_OBJECT};
    assert(stage_chain_build(s,cache) && cache->runs==4);
    for(unsigned i=0;i<cache->runs;i++){
        assert(cache->run[i].first==i*3 && cache->run[i].count==3);
        stage_batch_light(s,s->batch+sequence[i]);
        assert(gu.enabled[GU_LIGHTING]==stage_kogane_batch_lit(sequence[i]));
        assert(city_batch_emission==(sequence[i]==rail ? 0x201500u:0x303030u));
    }
    stage_end_city_light();stage_city_light(0x808080,0x181814);stage_begin_city_light(s);
    stage_batch_light(s,s->batch+rail);assert(city_batch_emission==0x100b00u);
    /* A replay may end with a different enable state than the CPU last
       submitted. The outgoing scope must explicitly disable GE lighting. */
    stage_batch_light(s,s->batch+ids[0]);sceGuEnable(GU_LIGHTING);
    stage_end_city_light();assert(!city_light_active && !gu.enabled[GU_LIGHTING]);
    stage_city_light(0xffffff,0);stage_begin_city_light(s);
    assert(!city_light_active && !gu.enabled[GU_LIGHTING]);stage_end_city_light();
    stage_chain_forget();
}
int main(int argc,char **argv)
{
    assert(argc>1);char directory[1024];strcpy(directory,argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    capture_unordered=1;capture_visible_only=1;
    unsigned long long saved=0,calls=0,hits=0,builds=0;
#if JGR_FPS_LOGGING
    unsigned long long near_total=0,far_total=0;
#endif
    for(int a=1;a<argc;a++) {
        Stage s={0};load(&s,argv[a]);prepare_clip_groups(&s);
        char side[1024];strcpy(side,argv[a]);strcpy(strrchr(side,'.'),".jrs");assert(!stage_render_load(&s,side));
        strcpy(strrchr(side,'.'),".jvo");assert(!stage_visibility_load(&s,side));
        if(source_render.h->stage==2){check_roof_depth_state(&s);check_roof_overlap(&s);}
        stage_apply_sign_offsets(&s);assert(!citysky_bind_stage(&s,source_render.h->stage));
        unsigned mesh[6];stage_reduce_city_mesh(&s,mesh);stage_palette_prepare(&s);
        /* Authored banks skip runtime reduction; the real loader still
           builds their command packets. This fixture uses a direct loader. */
        cache_commands(&s);
        if(source_render.h->stage==2)check_kogane_batch_light(&s);
        if(source_render.h->key==0xbcc41b89u) {
            unsigned checked=0;
            for(unsigned i=0;i<s.h->n_batch;i++) {
                const JgsBatch *b=s.batch+i;
                if(!stage_window_batch(&s,b))continue;
                StageDrawEntry entry={i,0,0};
                assert(!stage_chain_eligible(&s,&entry));
                assert(!stage_far_batch_eligible(&s,&entry,stage_sampler_key(&s,b),0,0,stage_batch_alpha(&s,b)));
                checked++;
            }
            assert(checked);
        }
        command_cache_enabled=2;stage_city_plan_mode(1);stage_material_order_mode(1);
        unsigned work_before[6];stage_chain_totals(work_before);
        for(unsigned view=0;view<32;view++)for(unsigned palette=0;palette<2;palette++) {
            stage_city_light(source_render.h->stage==2 && palette ? 0x808080u:0xffffffu,0);
            const float eye[3]={856.979370f,67.856506f,-934.065308f};float yaw=.353f+view*.19634954f;
            capture_view=view;stage_palette_mode(palette);stage_chain_mode(0);
            for(unsigned warm=0;warm<32;warm++)rendered(&s,eye,yaw,-.09f,38);
            uint64_t hash=capture_hash;unsigned tris=capture_triangles;
            int binds=s.texswitch;unsigned n=draw_calls;
#if JGR_FPS_LOGGING
            check_geometry(&s);unsigned near=geometry[FPS_GEOMETRY_CITY_NEAR],far=geometry[FPS_GEOMETRY_CITY_FAR];
            near_total+=near;far_total+=far;
            stage_visible_list_mode(0);rendered(&s,eye,yaw,-.09f,38);check_geometry(&s);
            assert(near==geometry[FPS_GEOMETRY_CITY_NEAR] && far==geometry[FPS_GEOMETRY_CITY_FAR]);
            stage_visible_list_mode(1);
#endif
            for(unsigned repeat=0;repeat<3;repeat++) {
                stage_chain_mode(1);rendered(&s,eye,yaw,-.09f,38);
#if JGR_FPS_LOGGING
                check_geometry(&s);
                assert(near==geometry[FPS_GEOMETRY_CITY_NEAR] && far==geometry[FPS_GEOMETRY_CITY_FAR]);
#endif
                if(hash!=capture_hash || tris!=capture_triangles || binds!=s.texswitch || n!=draw_calls) {
                    fprintf(stderr,"chain mismatch stage=%u view=%u palette=%u repeat=%u tris=%u/%u binds=%d/%d draws=%u/%u\n",
                        source_render.h->stage,view,palette,repeat,tris,capture_triangles,binds,s.texswitch,n,draw_calls);abort();
                }
            }
            /* A changed second draw in this frame cannot rewrite a list
               already queued to the GE. A natural frame fence permits it. */
            if(city_chain_live && city_chain_cache.runs) {
                unsigned old[4096];memcpy(old,city_chain_cache.words,sizeof old);
                stage_prepared.draw[0].mask^=1;
                assert(!stage_chain_prepare(&s,0,0,stage_prepared.planes));
                assert(!memcmp(old,city_chain_cache.words,sizeof old));
                stage_prepared.draw[0].mask^=1;
            }
        }
        unsigned after[6];stage_chain_totals(after);
        saved+=after[4]-work_before[4];calls+=after[3]-work_before[3];hits+=after[1]-work_before[1];builds+=after[2]-work_before[2];
        printf("chain stage=%u calls=%u batches=%u hits=%u builds=%u\n",source_render.h->stage,after[3]-work_before[3],after[4]-work_before[4],after[1]-work_before[1],after[2]-work_before[2]);
        stage_chain_frame_begin();
        /* Overflow must fall back, then remember the failed snapshot so a
           stationary view does not spend each frame compiling it again. */
        StageDrawEntry eligible={0};unsigned found=0;
        for(unsigned k=0;k<command_count;k++) {
            eligible=(StageDrawEntry){k,0,STAGE_DRAW_OBJECT};
            if(stage_chain_eligible(&s,&eligible)){found=1;break;}
        }
        assert(found);stage_prepared.draw_count[0]=STAGE_DRAW_ENTRIES;
        for(unsigned k=0;k<STAGE_DRAW_ENTRIES;k++)stage_prepared.draw[k]=eligible;
        stage_chain_forget();assert(!stage_chain_prepare(&s,0,0,stage_prepared.planes));
        assert(!city_chain_cache.valid && city_chain_cache.used<=4096);
        unsigned compiled=city_chain_work[2];
        assert(!stage_chain_prepare(&s,0,0,stage_prepared.planes));assert(compiled==city_chain_work[2]);
        /* A diagnostic lease survives frame fences and restoring the
           production mode, until its records have actually been saved. */
        unsigned bytes=0;void *memory=stage_chain_probe_memory(&bytes);
        assert(memory && bytes==16384);memset(memory,0xa5,bytes);
        stage_chain_mode(1);stage_chain_frame_begin();
        assert(!stage_chain_prepare(&s,0,0,stage_prepared.planes));
        for(unsigned k=0;k<bytes;k++)assert(((unsigned char *)memory)[k]==0xa5);
        assert(!stage_chain_probe_memory(&bytes) && bytes==0);
        stage_chain_probe_release();assert(!city_chain_leased && !city_chain_cache.owner);
        stage_chain_forget();stage_prepared_forget();stage_visibility_forget(&s);stage_render_forget(&s);forget_textures(&s);
        free(s.clip_groups);free(s.object_passes);if(!s.batch_bounds_borrowed)free(s.batch_bounds);free(s.prop_draw_cache);free(s.base);
    }
    assert(saved>calls && calls && hits && builds);
#if JGR_FPS_LOGGING
    assert(near_total && far_total);
    printf("geometry counters match recorded submissions: near=%llu far=%llu, list/scan/chain\n",near_total,far_total);
#endif
    printf("city chain checks passed: covered=%llu chains=%llu hits=%llu builds=%llu bytes=%zu\n",saved,calls,hits,builds,sizeof city_chain_cache);
}
