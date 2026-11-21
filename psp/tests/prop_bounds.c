#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "shibuya_gates.c"
#include "city_openings.c"
BarrierPlacement barrier_placements[6];
ColTri barrier_collision[10];
OpeningType shibuya_door_types[4];
unsigned shibuya_door_motions[4][2];
OpeningPlacement shibuya_door_placements[8];
float shibuya_door_lights[63][8];
#include "prop_bounds_reference.inc"
float player_fsca_sin(int a)
{unsigned angle=(unsigned)a&65535u;return angle%16384 ? sinf(angle*(6.2831853071795864769f/65536.f)):(float[]){0,1,0,-1}[angle/16384];}
static void read_part(const char *path,unsigned offset,void *out,size_t bytes)
{FILE *f=fopen(path,"rb");assert(f && !fseek(f,offset,SEEK_SET) && fread(out,1,bytes,f)==bytes);fclose(f);}
static void planes_from_clip(const float *c,float p[6][4])
{
    for(int j=0;j<6;j++) {
        float n=0;for(int k=0;k<4;k++)p[j][k]=c[12+k]+(j&1 ? -1:1)*c[(j/2)*4+k];
        for(int k=0;k<3;k++)n+=p[j][k]*p[j][k];n=sqrtf(n);
        for(int k=0;k<4;k++)p[j][k]/=n;
    }
}
static unsigned load_neighbours(const char *path,unsigned sector,int neighbours[256])
{
    FILE *f=fopen(path,"rb");assert(f);unsigned head[9];assert(fread(head,4,9,f)==9 && !memcmp(head,"ZON1",4));
    for(unsigned i=0;i<head[2];i++){unsigned rec[10];assert(fread(rec,4,10,f)==10);assert(!fseek(f,(rec[8]+rec[9])*144,SEEK_CUR));}
    unsigned result=0;
    for(unsigned i=0;i<head[1];i++) {
        unsigned count;assert(fread(&count,4,1,f)==1 && count<=256);
        if(i==sector){assert(fread(neighbours,4,count,f)==count);result=count;}
        else assert(!fseek(f,count*4,SEEK_CUR));
    }
    fclose(f);return result;
}
static int nearby(unsigned sector,const int *neighbours,unsigned count)
{if(sector==38)return 1;for(unsigned i=0;i<count;i++)if(neighbours[i]==(int)sector)return 1;return 0;}
static unsigned cases,rejected,reference_bones,candidate_bones;
static void check_scene(ShibuyaGates *g,CityOpenings *h)
{
    /* Exact clip matrix from the 60-rejected-triangle hardware capture. */
    const unsigned clip_bits[16]={0xbf76823f,0,0x3e5350ee,0x448150cc,0x3d0a2934,0x3fdd7d84,0x3e212b99,0x409608f6,
        0x3e55b6ee,0xbdbdbe3e,0x3f794e80,0x443a73f0,0x3e55a858,0xbdbdb14b,0x3f793d7c,0x443e6713};
    float clip[16];memcpy(clip,clip_bits,sizeof clip);
    unsigned active_gates[6],active_doors[8];
    for(unsigned i=0;i<6;i++)active_gates[i]=g->barriers[i].active;
    for(unsigned i=0;i<8;i++)active_doors[i]=h->objects[i].active;
    for(unsigned frame=0;frame<240;frame++) {
        float planes[6][4];planes_from_clip(clip,planes);
        if(frame)for(unsigned p=0;p<6;p++)planes[p][3]+=sinf(frame*.11f+p)*400;
        if(frame%31==30)planes[2][3]=NAN; /* uncertain means draw */
        for(unsigned i=0;i<6;i++) {
            Barrier *b=g->barriers+i;b->active=frame ? 1:active_gates[i];
            b->phase=frame>=30 && frame<80;b->frame=b->phase ? frame-30:0;
        }
        for(unsigned i=0;i<8;i++) {
            OpeningObject *o=h->objects+i;o->active=frame ? 1:active_doors[i];
            o->state.phase=frame>=40 && frame<60 ? 2:1;o->state.frame=frame%20;
            o->state.mirror=frame&1 ? -1:1;o->state.variant=frame&1;
        }
        uint64_t expected=0;unsigned bones[2],gu_calls[2],before[6],after[6];chars_prop_bounds_totals(before);
        for(unsigned mode=0;mode<2;mode++) {
            record_reset();chars_frame_begin();chars_prop_bounds_mode(mode);chars_static_props_mode(1);
#if JGR_PROP_WORK_PROBE
            unsigned work_before[12],work_after[12];chars_prop_work_totals(work_before);
#endif
            chars_prop_work_scope(1);
            unsigned start=preparation_profile.built_bones+preparation_profile.reused_bones;
            const float eye[3]={868.217834f,67.856583f,-961.877991f},forward[3]={.208650f,0,.973595f};
            for(unsigned pass=0;pass<2;pass++) {
                if(mode){shibuya_gates_draw(g,eye,forward,planes,NULL,(int)pass);city_openings_draw(h,eye,forward,planes,NULL,(int)pass);}
                else {shibuya_gates_draw_reference(g,eye,forward,planes,(int)pass);city_openings_draw_reference(h,eye,forward,planes,(int)pass);}
            }
            chars_prop_work_scope(0);
#if JGR_PROP_WORK_PROBE
            chars_prop_work_totals(work_after);
            assert(work_after[0]-work_before[0]==1);
            assert(work_after[8]-work_before[8]<=9*(work_after[7]-work_before[7]));
            assert(!prop_work_active && !work_after[10] && !work_after[11]); /* host has no PSP clock */
#endif
            bones[mode]=preparation_profile.built_bones+preparation_profile.reused_bones-start;gu_calls[mode]=test_gu_calls;
            /* A following renderer must establish the same effective state. */
            float root[16];m_ident(root);chars_draw_material_bind_clipped(&g->model,0,root,0,NULL);
            chars_frame_end();if(!mode)expected=draw_hash;else assert(draw_hash==expected);
        }
        chars_prop_bounds_totals(after);rejected+=after[1]-before[1];
        assert(bones[1]<=bones[0]);reference_bones+=bones[0];candidate_bones+=bones[1];cases++;
        if(!frame) {
            assert(bones[1]<bones[0] && gu_calls[1]<gu_calls[0]);
            printf("recorded view: prepared bones=%u->%u GU calls=%u->%u rejected=%u source_vertices=%u source_triangles=%u\n",
                bones[0],bones[1],gu_calls[0],gu_calls[1],after[1]-before[1],after[4]-before[4],after[5]-before[5]);
        }
    }
}
static void check_unknown(void)
{
    CharBindBound b={0};chars_prop_bounds_mode(1);float p[6][4]={{0,0,0,-100}};
    assert(chars_bind_bound_visible(&b,p,0));
    Fixture f;Chars c={0};synthetic(&c,&f);float root[16];m_ident(root);
    c.chars[0].nbones=c.h->n_bones+1;chars_bind_bound_prepare(&c,0,root,&b);assert(!b.valid);
    c.chars[0].nbones=1;root[12]=1;chars_bind_bound_prepare(&c,0,root,&b);assert(!b.valid);
    root[12]=0;f.vertices[0].x=INFINITY;chars_bind_bound_prepare(&c,0,root,&b);assert(!b.valid);
}
static void check_shibuya_task_views(ShibuyaGates *g,CityOpenings *h)
{
    /* Isolate each live owner under a frustum that contains the whole city. */
    const float planes[6][4]={{1,0,0,10000},{-1,0,0,10000},{0,1,0,10000},{0,-1,0,10000},{0,0,1,10000},{0,0,-1,10000}};
    const float forward[3]={0,0,1};
    const struct {float side,forward;int valid,visible;} views[]={
        {0,110,1,1}, {0,2100,1,0}, {40,0,1,0}, {0,2100,0,1}
    };
    for(unsigned i=0;i<6;i++)g->barriers[i].active=i==0;
    for(unsigned i=0;i<8;i++)h->objects[i].active=i==0;
    h->objects[0].state=(OpeningState){.phase=1,.mirror=1};
    for(unsigned door=0;door<2;door++){
        const float *p=door ? h->placements[0].position:barrier_placements[0].position;
        for(unsigned trial=0;trial<sizeof views/sizeof *views;trial++){
            float eye[3]={p[0]-views[trial].side,p[1],p[2]-views[trial].forward};
            ObjectView view={.valid=views[trial].valid,.fz=1,.horizontal=1,.tangent=.8f,
                .cx=eye[0],.cz=eye[2]+800,.radius2=1200.f*1200.f,.pickup_back=26};
            memcpy(view.eye,eye,sizeof eye);
            record_reset();chars_frame_begin();
            for(int pass=0;pass<2;pass++){
                if(door)city_openings_draw(h,eye,forward,planes,&view,pass);
                else shibuya_gates_draw(g,eye,forward,planes,&view,pass);
            }
            chars_frame_end();
            assert((draw_calls>0)==views[trial].visible);
        }
    }
}
int main(int argc,char **argv)
{
    check_unknown();if(argc==1){puts("prop bounds checks passed (no real asset fixtures)");return 0;}assert(argc==7);
    ShibuyaGates *g=calloc(1,sizeof *g);CityOpenings *h=calloc(1,sizeof *h);assert(g && h);
    load(&g->model,argv[1]);load(&h->models,argv[2]);
    read_part(argv[3],64,barrier_placements,sizeof barrier_placements);
    read_part(argv[4],144,shibuya_door_types,sizeof shibuya_door_types);read_part(argv[4],256,shibuya_door_motions,sizeof shibuya_door_motions);
    read_part(argv[4],720,shibuya_door_placements,sizeof shibuya_door_placements);read_part(argv[4],1392,shibuya_door_lights,sizeof shibuya_door_lights);
    unsigned motion[3];read_part(argv[6],0,motion,sizeof motion);assert(!memcmp(motion,"SDM1",4));
    h->motion_image=malloc(motion[2]);assert(h->motion_image);read_part(argv[6],12,h->motion_image,motion[2]);
    h->njs.image=h->motion_image;h->njs.base=motion[1];h->njs.length=motion[2];
    h->stage=1;h->sector=38;h->sectors=63;h->count=8;h->types=shibuya_door_types;h->placements=shibuya_door_placements;h->lights=shibuya_door_lights;
    int neighbours[256];unsigned count=load_neighbours(argv[5],38,neighbours);
    for(unsigned i=0;i<6;i++) {
        Barrier *b=g->barriers+i;const BarrierPlacement *p=barrier_placements+i;m_ident(b->root);
        source_trs_apply(p->position,p->angles,(float[3]){1,1,1},b->root,player_fsca_sin);
        b->active=nearby(p->sector,neighbours,count);chars_bind_bound_prepare(&g->model,0,b->root,&b->bind_bound);assert(b->bind_bound.valid);
    }
    for(unsigned i=0;i<8;i++) {
        OpeningObject *o=h->objects+i;const OpeningPlacement *p=h->placements+i;m_ident(o->root);
        float scale[3]={fabsf(p->scale[0]),fabsf(p->scale[1]),fabsf(p->scale[2])};source_trs_apply(p->position,p->angles,scale,o->root,player_fsca_sin);
        o->active=nearby(p->sector,neighbours,count);
        for(unsigned mirror=0;mirror<2;mirror++) {
            float root[16];memcpy(root,o->root,sizeof root);if(mirror)for(unsigned k=0;k<3;k++)root[k*4+2]=-root[k*4+2];
            chars_bind_bound_prepare(&h->models,p->type,root,o->bind_bound+mirror);assert(o->bind_bound[mirror].valid);
        }
    }
    check_scene(g,h);assert(rejected && candidate_bones<reference_bones);
    check_shibuya_task_views(g,h);
    forget_packets(&g->model);forget_packets(&h->models);forget_preparation(&g->model);forget_preparation(&h->models);
    free(g->model.base);free(h->models.base);free(h->motion_image);free(g);free(h);
    printf("prop bounds checks passed frames=%u rejected=%u prepared_bones=%u->%u; animated/mirrored/unknown cases preserve geometry and state\n",cases,rejected,reference_bones,candidate_bones);return 0;
}
