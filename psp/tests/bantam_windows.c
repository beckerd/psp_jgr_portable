/* Exercise the real opening renderer with the disc-prepared window bank. */
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "shibuya_gates.c"
#include "city_openings.c"
#include "traffic_draw.h"
BarrierPlacement barrier_placements[6];
ColTri barrier_collision[10];
unsigned shibuya_door_motions[4][2];
#include "prop_bounds_reference.inc"
static void read_part(const char *path,unsigned offset,void *out,size_t bytes)
{FILE *f=fopen(path,"rb");assert(f && !fseek(f,offset,SEEK_SET) && fread(out,1,bytes,f)==bytes);fclose(f);}
static float source_sin(int a)
{unsigned angle=(unsigned)a&65535u;return angle%16384 ? sinf(angle*(6.2831853071795864769f/65536.f)):(float[]){0,1,0,-1}[angle/16384];}
static uint64_t render(CityOpenings *h,const float eye[3],const float planes[6][4],const ObjectView *range,int reference)
{
    const float forward[3]={.00403f,0,.9999919f};
    record_reset();chars_frame_begin();
    for(int pass=0;pass<2;pass++) {
        if(reference)city_openings_draw_reference(h,eye,forward,planes,pass);
        else city_openings_draw(h,eye,forward,planes,range,pass);
    }
    assert(!material_cache_instance && !world_planes);chars_frame_end();return draw_hash;
}
static void detailed_cases(CityOpenings *h)
{
    const OpeningPlacement *p=h->placements;
    for(unsigned i=0;i<h->count;i++)h->objects[i].active=i==0;
    for(unsigned mirror=0;mirror<2;mirror++)for(unsigned frame=0;frame<61;frame++) {
        OpeningObject *o=h->objects;
        o->state.phase=frame ? 2:1;o->state.frame=frame ? (frame-1)*.5f:0;
        o->state.mirror=mirror ? -1:1;
        for(unsigned far=0;far<2;far++) {
            if(!frame && far)continue;
            float eye[3]={p->position[0],p->position[1],p->position[2]-(far ? 1000:200)};
            for(unsigned clipped=0;clipped<2;clipped++) {
                float planes[6][4]={{1,0,0,-p->position[0]},{0,0,0,1},{0,0,0,1},
                    {0,0,0,1},{0,0,0,1},{0,0,0,1}};
                const float (*clip)[4]=clipped ? planes:NULL;
                uint64_t expected=render(h,eye,clip,NULL,1);
                assert(render(h,eye,clip,NULL,0)==expected);
            }
        }
    }
    puts("near windows and every half-frame of breaking preserve the detailed draw stream, including clipping/mirrors");
}
static void distant_cases(CityOpenings *h)
{
    const float eye[3]={565.10f,43.96f,-903.52f},forward[3]={.00403f,0,.9999919f};
    ObjectView camera,range;object_view_setup(&camera,5,eye,forward,1,1);traffic_view_setup(&range,&camera,650,1000);
    for(unsigned i=0;i<h->count;i++) {
        h->objects[i].active=h->types[h->placements[i].type].kind==OPENING_WINDOW;
        h->objects[i].state=(OpeningState){.phase=1,.mirror=1};
        if(h->objects[i].active)assert(opening_draw_model(h,i,eye)==2 &&
            object_circle_visible(&range,h->placements[i].position[0],h->placements[i].position[1],h->placements[i].position[2]));
    }
    render(h,eye,NULL,NULL,1);assert(draw_triangles==1300 && draw_calls==120);
    render(h,eye,NULL,&range,0);assert(draw_triangles==320 && draw_calls==80);
    /* Warm all 640 far vertices, then check they remain resident. */
    CharMaterialCacheProfile before,after;chars_material_cache_profile(&before);
    uint64_t hash=render(h,eye,NULL,&range,0);chars_material_cache_profile(&after);
    assert(after.hits==80 && !after.misses && after.vertices==640);
    OpeningPlacement selected[12];OpeningType types[3];
    memcpy(selected,h->placements,sizeof selected);memcpy(types,h->types,2*sizeof *types);types[2]=types[0];
    const OpeningPlacement *saved_places=h->placements;const OpeningType *saved_types=h->types;
    for(unsigned i=0;i<h->count;i++)if(h->objects[i].active)selected[i].type=2;
    h->placements=selected;h->types=types;
    /* Independent old traversal explicitly draws the authored far model. */
    assert(render(h,eye,NULL,NULL,1)==hash);
    h->placements=saved_places;h->types=saved_types;
    chars_static_props_mode(0);
    assert(render(h,eye,NULL,&range,0)==hash); /* uncached pose path uses the same far tree */
    chars_static_props_mode(1);
    for(unsigned sector=0;sector<71;sector++) {
        h->sector=sector;render(h,eye,NULL,&range,0);
        assert(draw_triangles==(opening_window_visible(sector) ? 320u:0u));
    }
    h->sector=41;
    puts("saved-view windows: 1300 -> 320 triangles, 120 -> 80 batches; 640 vertices/80 hits and zero misses after warmup");
}
static void boundaries(CityOpenings *h)
{
    for(unsigned i=0;i<h->count;i++)h->objects[i].active=i==0;
    OpeningObject *o=h->objects;const float *p=h->placements[0].position;
    float eye[3]={p[0],p[1],p[2]-249.99f};
    assert(opening_draw_model(h,0,eye)==0);
    eye[2]=p[2]-250;assert(opening_draw_model(h,0,eye)==2);
    eye[2]=p[2]-250.01f;assert(opening_draw_model(h,0,eye)==2);
    eye[2]=NAN;assert(opening_draw_model(h,0,eye)==0);eye[2]=p[2]-1000;
    /* Range checks are XZ placement checks, with invalid views failing open. */
    ObjectView range={.valid=1,.cx=p[0],.cz=p[2]-1000,.radius2=1000000};
    render(h,eye,NULL,&range,0);assert(draw_triangles==32);
    range.cz-=.1f;render(h,eye,NULL,&range,0);assert(!draw_calls && !test_gu_calls);
    range.valid=0;render(h,eye,NULL,&range,0);assert(draw_triangles==32);
    o->state.phase=5;render(h,eye,NULL,NULL,0);assert(!draw_calls);
    o->state.phase=1;o->active=0;render(h,eye,NULL,NULL,0);assert(!draw_calls);
    puts("LOD threshold, range boundary, invalid view, indoor suppression, broken and inactive cases passed");
}
static void doors(CityOpenings *h)
{
    for(unsigned i=0;i<h->count;i++)h->objects[i].active=h->types[h->placements[i].type].kind==OPENING_DOOR;
    for(unsigned frame=0;frame<23;frame++)for(unsigned mirror=0;mirror<2;mirror++) {
        for(unsigned i=0;i<h->count;i++)h->objects[i].state=(OpeningState){.phase=2,.frame=frame,.mirror=mirror ? -1:1};
        const float eye[3]={565.10f,43.96f,-903.52f};
        uint64_t expected=render(h,eye,NULL,NULL,1);
        assert(draw_triangles==16 && render(h,eye,NULL,NULL,0)==expected);
    }
    puts("both doors retain the detailed geometry through every animation frame and mirror direction");
}
int main(int argc,char **argv)
{
    assert(argc==3);CityOpenings *h=calloc(1,sizeof *h);assert(h);load(&h->models,argv[1]);
    assert(h->models.h->n_chars==3 && h->models.h->n_motions==3);
    OpeningType types[2];OpeningPlacement places[12];float lights[71][8];
    read_part(argv[2],112,types,sizeof types);read_part(argv[2],400,places,sizeof places);read_part(argv[2],976,lights,sizeof lights);
    h->stage=5;h->sector=41;h->sectors=71;h->count=12;h->types=types;h->placements=places;h->lights=lights;
    for(unsigned i=0;i<h->count;i++) {
        OpeningObject *o=h->objects+i;const OpeningPlacement *p=places+i;m_ident(o->root);
        float scale[3]={fabsf(p->scale[0]),fabsf(p->scale[1]),fabsf(p->scale[2])};
        source_trs_apply(p->position,p->angles,scale,o->root,source_sin);
        o->state=(OpeningState){.phase=1,.mirror=1};
    }
    detailed_cases(h);distant_cases(h);boundaries(h);doors(h);
    forget_packets(&h->models);free(h->models.base);free(h);
    puts("Bantam window rendering checks passed");return 0;
}
