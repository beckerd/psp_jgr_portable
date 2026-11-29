/* Freshly prepared source faces: no reconstruction, valid offsets and
 * conservative clipping while the camera moves around every static object. */
static void observe_authored(int,int,int,const void *,const void *);
#define JGR_TEST_DRAW_OBSERVER observe_authored
#define STAGE_DISTANCE_NO_MAIN 1
#include "stage_distance.c"
#include "citysky.h"
static int observing;
static float authored_guard[6][4];
static unsigned checked_views,checked_vertices;
static int checking_lights;
static unsigned light_bias_count[4];
static uint64_t light_triangles;
static void observe_authored(int primitive,int format,int count,const void *indices,const void *vertices)
{
    (void)format;
    const unsigned short *ix=indices;const JgsVert *v=vertices;
    if(checking_lights){
        assert(gu_depthoffset<=3 && gu.depthmask==GU_FALSE);
        light_bias_count[gu_depthoffset]+=count/3;
        for(int i=0;i<count;i+=3) {
            unsigned h=2166136261u;
            for(int j=i;j<i+3;j++)h=visibility_hash(h,v+(ix ? ix[j]:j),sizeof *v);
            light_triangles+=h;
        }
    }
    if(!observing)return;
    assert(primitive==GU_TRIANGLES && count%3==0);
    for(unsigned i=0;i<(unsigned)count;i++) {
        const JgsVert *p=v+(ix ? ix[i]:i);
        assert(isfinite(p->x) && isfinite(p->y) && isfinite(p->z) && isfinite(p->u) && isfinite(p->v));
        for(unsigned k=0;k<6;k++) {
            const float *q=authored_guard[k];
            double d=(double)q[0]*p->x+(double)q[1]*p->y+(double)q[2]*p->z+q[3];
            assert(d>-.25);
        }
        checked_vertices++;
    }
}
static void check_light_layers(Stage *s)
{
    assert(stage_geometry_fingerprint(s)==0x4894d2f2u);
    unsigned biased=0;
    checking_lights=1;
    for(unsigned i=0;i<s->h->n_obj;i++){
        const JgsObj *o=s->obj+i;
        for(unsigned frame=0;frame<9;frame++){
            float yaw=frame*.78539816f,eye[3]={o->cx+12*sinf(yaw),o->cy,o->cz+12*cosf(yaw)};
            float clip[16],planes[6][4],fwd[3];
            camera(eye,yaw+3.14159265f,clip,planes,fwd);
            uint64_t reference_hash=0;unsigned reference_count=0;
            for(unsigned fixed=0;fixed<2;fixed++){
                grind_light_owner=fixed ? s:NULL;
                record_reset();light_triangles=0;memset(light_bias_count,0,sizeof light_bias_count);
                stage_draw_placed_object(s,NULL,i,frame ? clip:NULL,1,.25f);
                assert(!gu_depthoffset);
                if(!fixed){reference_hash=light_triangles;reference_count=draw_triangles;}
                else {
                    assert(light_triangles==reference_hash && draw_triangles==reference_count);
                    if(!frame)biased+=draw_triangles-light_bias_count[0];
                }
            }
        }
    }
    assert(biased==46);checking_lights=0;grind_light_owner=NULL;
}
int main(int argc,char **argv)
{
    assert(argc==7);
    const unsigned stages[]={1,2,3,5,6,7},signs[]={263,88,1073,130,40};
    unsigned checked_signs=0;
    char directory[1024];snprintf(directory,sizeof directory,"%s",argv[1]);*strrchr(directory,'/')=0;
    load_numbers(directory,"source_data_mixed_object_view_h__small_0.jsd",test_small,sizeof test_small);
    load_numbers(directory,"source_data_mixed_stage_render_inc__volume_0.jsd",test_volume,sizeof test_volume);
    load_numbers(directory,"source_data_mixed_stage_render_inc__seeds_0.jsd",test_seeds,sizeof test_seeds);
    char tunnel_path[1024];snprintf(tunnel_path,sizeof tunnel_path,"%s/source_data_ptr_kogane_tunnel_materials.jsd",directory);
    FILE *tunnel=fopen(tunnel_path,"rb");assert(tunnel);
    assert(!fseek(tunnel,64,SEEK_SET) && fread(test_tunnel,1,sizeof test_tunnel,tunnel)==sizeof test_tunnel);fclose(tunnel);
    for(unsigned city=0;city<6;city++) {
        Stage s={0};load(&s,argv[city+1]);assert(stage_has_authored_geometry(&s));
        if(city<5) {
            char path[1024];snprintf(path,sizeof path,"%s",argv[city+1]);strcpy(strrchr(path,'.'),".jrs");assert(!stage_render_load(&s,path));
            strcpy(strrchr(path,'.'),".jvo");assert(!stage_visibility_load(&s,path));
            assert(stage_apply_sign_offsets(&s)==(int)signs[city]);
            assert(stage_apply_sign_offsets(&s)==(int)signs[city]);
            checked_signs+=signs[city];
            assert(!citysky_bind_stage(&s,stages[city]));
        }
        unsigned out[6];
        assert(city<5 ? stage_restore_native_mesh(&s,out):stage_restore_light_mesh(&s,out));
        for(unsigned i=0;i<6;i++)assert(!out[i]);
        stage_reduce_city_mesh(&s,out);
        assert(!s.native_mesh_batches && !s.native_mesh_indices && !s.mesh_reduced);
        if(stages[city]==1) {
            stage_apply_graffiti_backings(&s);
            stage_apply_shelter_uvs(&s);
        }
        assert(stage_remove_zero_area(&s)==(stages[city]==1 ? 333u:0u));
        assert(stage_remove_zero_area(&s)==0);
        if(stages[city]==2) {
            for(unsigned t=0;t<26;t++)assert(test_tunnel[t]<s.h->n_batch && !stage_batch_alpha(&s,s.batch+test_tunnel[t]));
            assert(stage_reduce_water_mesh(&s,out));
            const JgsObj *water=s.obj+261;unsigned triangles=0;
            for(unsigned b=water->first_batch;b<water->first_batch+water->n_batch;b++)triangles+=s.batch[b].n_idx/3;
            assert(triangles==8);
        }
        for(unsigned i=0;i<s.h->n_obj;i++) {
            const JgsObj *o=s.obj+i;
            /* Instanced props already have their own local/world clip tests. */
            if(stage_object_instance(&s,i) || o->flags&JGS_O_SKY)continue;
            for(unsigned frame=0;frame<8;frame++) {
                float yaw=frame*.78539816f,r=frame%3 ? o->r*.7f:12.f;
                float eye[3]={o->cx+r*sinf(yaw),o->cy+(frame%5-2.f)*25.f,o->cz+r*cosf(yaw)};
                float clip[16],planes[6][4],forward[3];camera(eye,yaw+3.14159265f,clip,planes,forward);
                clip_planes(clip,planes,authored_guard);stage_frame_begin();record_reset();observing=1;
                for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++)
                    draw_batch_geometry(&s,s.batch+b,planes,authored_guard,63,1);
                observing=0;checked_views++;
            }
        }
        if(city==5)check_light_layers(&s);
        stage_free(&s);
    }
    assert(checked_views>10000 && checked_vertices>10000);
    printf("authored geometry checks passed: %u moving views, %u clipped vertices, %u sign offsets\n",checked_views,checked_vertices,checked_signs);
    return 0;
}
