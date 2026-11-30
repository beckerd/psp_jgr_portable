/* Capture the original two owners and the shared packet at the same camera.
   The stencil bytes feed destination-alpha materials after receiver resolve. */
#define main shadow_player_screen_main
#include "shadow_player_screen.c"
#undef main
static const ShadowCityLodHeader *watched_bank;
static unsigned published;
static void record_shadow_writeback(const void *address,unsigned bytes)
{
    if(watched_bank && address==watched_bank){assert(bytes==watched_bank->size);published++;}
}
#define sceKernelDcacheWritebackRange(a,b) record_shadow_writeback((a),(b))
#define sceKernelDcacheInvalidateRange(a,b) ((void)(a),(void)(b))
#define sceKernelDcacheWritebackInvalidateRange(a,b) ((void)(a),(void)(b))
#include "../src/shadow_frame.c"

static ShadowFrame original,shared;
static unsigned views,savings,compared,winding_views;
static void partitioned_city(void)
{
    ShadowFrame *f=&shared;memset(f,0,sizeof *f);
    ShadowFramePackets *p=&f->out;
    p->screen_lens[0]=p->screen_lens[1]=1;p->nv=6;p->count=4;
    for(unsigned i=0;i<6;i++){
        p->vertices[i][0]=(i<3 ? 0:100)+(i%3);p->vertices[i][2]=-6;
    }
    const uint16_t source[]={3,4,5,0,1,2,0,4,5,3,5,4,3,4,5};
    memcpy(p->indices,source,sizeof source);
    p->range[0]=(ShadowFrameRange){.first=0,.count=9};
    p->range[1]=(ShadowFrameRange){.first=9,.count=3,.shared_city=1};
    p->range[2]=p->range[1];
    p->range[3]=(ShadowFrameRange){.first=12,.count=3};
    while(!partition_city_step(f)){}
    const uint16_t expected[]={0,4,5,0,1,2,3,4,5,3,5,4,3,4,5};
    assert(!memcmp(p->indices,expected,sizeof expected));
    assert(shadow_tail_indices(p->range,1)==3 && shadow_tail_indices(p->range,2)==3 &&
           !shadow_tail_indices(p->range+1,2) && !shadow_tail_indices(p->range+2,2) &&
           shadow_tail_indices(p->range+3,1)==3);
}
/* A captured skater can change camera, root, or lens while a new pose is
   pending. Compare its packed ranges to the same triangles in both passes. */
static void skater_replay_windings(void)
{
    float eye[16],lens[16];
    m_identity(eye);m_perspective(lens,1.1f,480.f/272.f,8.f,6000.f);
    memset(&shared,0,sizeof shared);
    ShadowFramePackets *p=&shared.out;
    const float vertices[][3]={{-6,-3,-50},{1,4,-50},{8,-3,-50},{-4,-1,-70},
        {-3,240,-55},{3,240,-52},{3,245,-55}};
    const uint16_t indices[]={0,1,2,2,1,3,4,5,6};
    memcpy(p->vertices,vertices,sizeof vertices);memcpy(p->indices,indices,sizeof indices);
    p->nv=7;p->ni=9;p->count=1;
    p->range[0]=(ShadowFrameRange){.count=9,.caster=1,.pieces=1};
    original.out=*p;
    assert(shadow_winding_projection(p->windings.projection,lens));
    while(!partition_skater_step(&shared)){}
    assert(p->range[0].actor.cw_only==1 && p->range[0].actor.ccw_only==1 && p->range[0].outside[0]==1);
    for(unsigned trial=0;trial<4;trial++) {
        memcpy(projection,lens,sizeof projection);
        if(trial==3)projection[0]*=.75f;
        unsigned counts[2];unsigned char reference[H][W];
        for(unsigned pass=0;pass<2;pass++) {
            ShadowFrameDisplay d={.actors=shadow_actor_packet_view(pass?p:&original.out),.actor_view=eye,.caster_mask=2};
            d.actor_delta[0][1]=trial==1?2.f:trial==2?-235.f:0.f;
            level_shadow_draw_begin(eye,projection);gu_used=0;level_shadow_draw_display(&d);
            for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++)scene[y][x]=(x%3)*.45f;
            memset(shaded,0,sizeof shaded);level_shadow_draw_world();counts[pass]=work.world_triangles;
            if(pass)assert(!memcmp(reference,stencil,sizeof reference));
            else memcpy(reference,stencil,sizeof reference);
        }
        assert(counts[0]==6 && counts[1]==(trial==0?2u:trial==1?4u:6u));
    }
}
static void nested_city_tails(void)
{
    ShadowFrame *f=&shared;memset(f,0,sizeof *f);
    ShadowFramePackets *p=&f->out;
    p->screen_lens[0]=p->screen_lens[1]=1;p->nv=3;p->count=1;
    for(unsigned i=0;i<3;i++){p->vertices[i][0]=i==0?0:i==1?30:100;p->vertices[i][2]=-6;}
    ShadowFrameRange *r=p->range;r->count=2100;
    unsigned source[3]={0};
    for(unsigned j=0;j<r->count;j+=3){
        unsigned id=(j/3+1)%3;source[id]++;for(unsigned k=0;k<3;k++)p->indices[j+k]=id;
    }
    while(!partition_city_step(f)){}
    unsigned n[3]={0},short_cut=r->count-shadow_tail_indices(r,2),wide_cut=r->count-shadow_tail_indices(r,1);
    assert(shadow_tail_unit(r)==9 && wide_cut>short_cut);
    for(unsigned j=0;j<r->count;j+=3){
        unsigned id=p->indices[j];assert(id<3 && p->indices[j+1]==id && p->indices[j+2]==id);n[id]++;
        if(j>=short_cut)assert(id>=1);
        if(j>=wide_cut)assert(id==2);
    }
    assert(!memcmp(n,source,sizeof n));
}
static void make_frame(ShadowFrame *f,const LevelShadow *s,const float view[16],const float planes[6][4],
                       const ShadowCityVisibility *vis,int optimize)
{
    memset(f,0,sizeof *f);
    memcpy(f->in.view,view,64);memcpy(f->in.projection,projection,64);memcpy(f->in.planes,planes,sizeof f->in.planes);
    f->in.assets=*s;if(!optimize)f->in.assets.shared_city_second=0;
    f->in.visibility=*vis;f->in.update_city=1;
    f->in.max_ranges=SHADOW_FRAME_PACKETS;f->in.max_indices=SHADOW_FRAME_INDICES;f->in.max_vertices=SHADOW_FRAME_VERTICES;
    while(!prepare_chunk(f)){}
    assert(!f->out.overflow);
}
static unsigned char world[H][W],world_alpha[H][W],actors[H][W],actor_alpha[H][W];
static void compare_render(ShadowFrame *f,const ShadowCityVisibility *vis,const float eye[3],const float view[16],int reference)
{
    level_shadow_draw_begin(view,projection);gu_used=0;
    ShadowFrameDisplay d={.city=shadow_city_packet_view(&f->out),.city_view=view,.caster_mask=1};
    memcpy(d.city_sector_mask,vis->mask,sizeof d.city_sector_mask);level_shadow_draw_display(&d);
    build_scene(eye,view);memset(shaded,0,sizeof shaded);memset(stencil,0,sizeof stencil);
    level_shadow_draw_world();
    if(reference){memcpy(world,shaded,sizeof world);memcpy(world_alpha,stencil,sizeof stencil);}
    else {assert(!memcmp(world,shaded,sizeof world));assert(!memcmp(world_alpha,stencil,sizeof stencil));}
    level_shadow_draw_receivers_begin();level_shadow_draw_receiver(1);
    static float street[H][W];memcpy(street,scene,sizeof scene);
    float higher[3]={eye[0],eye[1]-4,eye[2]};build_scene(higher,view);
    for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++) {
        float incoming=scene[y][x];scene[y][x]=street[y][x];
        if((x/30+y/24)%3 && incoming>street[y][x] && incoming<1){
            fragment(x,y,incoming);scene[y][x]=incoming;shaded[y][x]=0;
        }
    }
    level_shadow_draw_receivers_end();
    if(reference){memcpy(actors,shaded,sizeof actors);memcpy(actor_alpha,stencil,sizeof stencil);}
    else {assert(!memcmp(actors,shaded,sizeof actors));assert(!memcmp(actor_alpha,stencil,sizeof stencil));compared++;}
}
static void check(const LevelShadow *s,float eye[3],const float center[3],ShadowCityVisibility vis,int exhaustive)
{
    unsigned first=s->placements[s->shared_city_first].sector,second=s->placements[s->shared_city_second].sector;
    unsigned both=(1u<<first)|(1u<<second);
    float g[3],length=0;
    for(unsigned k=0;k<3;k++){g[k]=center[k]-eye[k];length+=g[k]*g[k];}
    for(unsigned k=0;k<3;k++)g[k]/=sqrtf(length);
    float view[16],up[3]={0,1,0},clip[16],planes[6][4];m_lookat(view,eye,g,up);m_mul(clip,projection,view);frustum_planes(clip,planes);
    memcpy(vis.eye,eye,12);vis.forward_x=g[0];vis.forward_z=g[2];
    make_frame(&original,s,view,planes,&vis,0);
    ShadowCityVisibility captured=vis;
    for(unsigned cap=exhaustive?1:3;cap<=3;cap++) {
        captured.mask[0]=(vis.mask[0]&~both)|((cap&1)?1u<<first:0)|((cap&2)?1u<<second:0);
        make_frame(&shared,s,view,planes,&captured,1);
        const ShadowFrameRange *owner=NULL;unsigned aliases=0;
        for(unsigned i=0;i<shared.out.city_packets;i++)if(shared.out.range[i].shared_city){
            const ShadowFrameRange *r=shared.out.range+i;
            if(owner)assert(owner->first==r->first && owner->count==r->count && owner->sector!=r->sector);
            owner=r;aliases++;
        }
        assert(aliases==2 && owner && owner->count);
        /* Both logical owners can be selected from a retained capture made
           while only one was eligible. Other volumes keep their old filters. */
        for(unsigned mask=exhaustive?0:3;mask<=3;mask++) {
            ShadowCityVisibility shown=vis;
            shown.mask[0]=(vis.mask[0]&~both)|((mask&1)?1u<<first:0)|((mask&2)?1u<<second:0);
            compare_render(&original,&shown,eye,view,1);
            unsigned base_world=work.world_triangles,base_actor=work.receiver_triangles;
            compare_render(&shared,&shown,eye,view,0);
            assert(work.world_triangles<=base_world && work.receiver_triangles<=base_actor);
            if(mask==3 && cap==3) {
                printf("view=%u windings=%u indices_saved=%u world_saved=%u receiver_saved=%u\n",views,
                       shared.out.windings.valid,original.out.ni-shared.out.ni,base_world-work.world_triangles,
                       base_actor-work.receiver_triangles);
                assert(original.out.ni==shared.out.ni+owner->count);
                assert(base_world-work.world_triangles==base_actor-work.receiver_triangles);
                if(shared.out.windings.valid)winding_views++;
                else assert(work.world_triangles==base_world);
                savings+=base_world-work.world_triangles;
            }
        }
    }
    views++;
}
enum { CITY_MESH_INDICES=6*SHADOW_CITY_ROTATED_VERTICES };
#include "shadow_city_boundary.inc"

static void city_check_variant(const LevelShadow *bank,unsigned model,const ShadowCityMesh *mesh,unsigned faces)
{
    const ShadowCityModel *source=bank->models+model;
    assert(mesh && mesh->ni==faces*3 && mesh->nv<source->nv);
    const uint8_t *positions=(const void *)(mesh->indices+mesh->ni);
    const float (*v)[3]=(const void *)(bank->city_image+source->vertices);
    const uint16_t *ix=(const void *)(bank->city_image+source->indices);
    for(unsigned j=0;j<mesh->ni;j++)assert(mesh->indices[j]<mesh->nv && positions[mesh->indices[j]]<source->nv);
    if(model==2) {
        assert(!(mesh->flags&SHADOW_CITY_MESH_CLOSED));
        city_check_open_variant(v,source->nv,ix,source->ni,mesh);
    } else assert(mesh->flags&SHADOW_CITY_MESH_CLOSED);
}

static const ShadowCityMesh *test_mesh(const LevelShadow *bank,unsigned offset)
{return (const void *)((const char *)bank->city_lods+offset);}

static void city_mesh_variants(LevelShadow *bank)
{
    const ShadowCityLodModel *row=(const void *)(bank->city_lods+1);
    for(unsigned i=0;i<3;i++){
        city_check_variant(bank,i,test_mesh(bank,row[i].distant_mesh),i==2?56:8);
        city_check_variant(bank,i,test_mesh(bank,row[i].middle_mesh),i==2?60:18);
        city_check_variant(bank,i,test_mesh(bank,row[i].near_mesh),i==2?80:24);
    }
    watched_bank=bank->city_lods;
    shadow_frame_publish_assets(bank);
    assert(published==1);
    watched_bank=NULL;
}

/* The synchronous camera repair and the ME must select the same prepared stream. */
typedef struct {
    const uint16_t *indices;
    const uint8_t *source;
    const float (*vertices)[3];
    float transform[16];
    unsigned nv,ni,seen;
} CityCaptureExpected;

static void check_city_variant_stream(void *context,const float (*vertices)[3],unsigned nv,
                                      const uint16_t *indices,unsigned ni)
{
    CityCaptureExpected *expected=context;
    if(nv!=expected->nv || !ni || expected->seen+ni>expected->ni)
        fprintf(stderr,"city stream depth=%g vertices=%u expected=%u indices=%u/%u\n",
                -expected->transform[11],nv,expected->nv,ni,expected->ni);
    assert(nv==expected->nv && ni>0 && expected->seen+ni<=expected->ni);
    assert(indices==expected->indices+expected->seen);
    for(unsigned j=0;j<nv;j++) {
        float point[3];
        shadow_point(point,expected->transform,expected->vertices[expected->source?expected->source[j]:j]);
        for(unsigned k=0;k<3;k++)assert(fabsf(vertices[j][k]-point[k])<.001f);
    }
    expected->seen+=ni;
}

static void check_city_capture(const LevelShadow *one,const float view[16],float far_depth,
                               const ShadowCityMesh *expected_mesh)
{
    const ShadowCityPlacement *p=one->placements;
    const ShadowCityModel *m=one->models+p->model;
    CityCaptureExpected test={.vertices=(const void *)(one->city_image+m->vertices)};
    chars_affine_multiply_distinct(test.transform,view,p->matrix);
    test.nv=expected_mesh->nv;test.ni=expected_mesh->ni;test.indices=expected_mesh->indices;
    test.source=(const uint8_t *)(expected_mesh->indices+expected_mesh->ni);
    test.seen=0;
    assert(level_shadow_city_render(one,view,NULL,far_depth,NULL,NULL,check_city_variant_stream,&test)==1);
    assert(test.seen==test.ni);
    test.seen=0;
    ShadowCityRotations rotations={0};
    ShadowCityJob job={.rotations=&rotations,.far_depth=far_depth};
    while(!shadow_city_job_step(&job,one,NULL,view,NULL,check_city_variant_stream,&test)){}
    assert(test.seen==test.ni);
}

static void current_camera_city_variants(const LevelShadow *bank)
{
    float projection[16];m_perspective(projection,1.1f,480.f/272.f,8.f,6000.f);
    ShadowClip expected_clip;shadow_clip_frame_setup(&expected_clip,projection);
    float far_depth=level_shadow_draw_cpu_projection(projection);
    assert(far_depth==-expected_clip.far_center[2]);
    unsigned i=0;
    while(i<bank->city->placements && (!bank->city_prepared[i].rotation_slot || bank->placements[i].model))i++;
    assert(i<bank->city->placements);
    LevelShadow one=*bank;
    ShadowCityHeader header=*bank->city;
    header.placements=1;one.city=&header;one.placements+=i;one.city_prepared+=i;
    const ShadowCityModel *m=one.models+one.placements->model;
    const ShadowCityLodModel *row=(const void *)(bank->city_lods+1);
    const ShadowCityMesh *close=test_mesh(bank,row->near_mesh),*middle=test_mesh(bank,row->middle_mesh);
    const ShadowCityMesh *distant=test_mesh(bank,row->distant_mesh);
    const float (*v)[3]=(const void *)(one.city_image+m->vertices);
    float zmin=INFINITY,zmax=-INFINITY;
    for(unsigned j=0;j<m->nv;j++) {
        float point[3];shadow_point(point,one.placements->matrix,v[j]);
        zmin=fminf(zmin,point[2]);zmax=fmaxf(zmax,point[2]);
    }
    float center=one.city_prepared->center[2],view[16];m_identity(view);
    view[11]=-center-m->radius-256.f;
    check_city_capture(&one,view,far_depth,distant);
    view[11]=-center-m->radius;
    assert(-(zmax+view[11])>192.f);
    check_city_capture(&one,view,far_depth,middle);
    check_city_capture(&one,view,-(zmin+view[11])+63.f,close);
    view[11]=-zmax-SHADOW_CITY_MIDDLE_MIN_DEPTH-1;
    check_city_capture(&one,view,far_depth,middle);
    /* World-then-view and cached rotation-then-translation can round the
       measured bound on opposite sides of a single float at this boundary. */
    assert(shadow_city_view_mesh(bank->city_lods,0,32,100,far_depth,16,132)==close);
    assert(shadow_city_view_mesh(bank->city_lods,0,32,100,far_depth,17,132)==middle);
    view[11]=-zmax-SHADOW_CITY_MIDDLE_MIN_DEPTH+1;
    check_city_capture(&one,view,far_depth,close);
    view[11]=-zmax+8.f;
    check_city_capture(&one,view,far_depth,close);
    check_city_capture(&one,view,0.f,close);

}


int main(int argc,char **argv)
{
    if(argc==4 && !strcmp(argv[1],"--reject")) {
        LevelShadow rejected={0};
        assert(level_shadow_load_for_wall_bake(&rejected,argv[2],argv[3],1)<0);
        assert(!rejected.city_image && !rejected.player_image && !rejected.city_lods);
        return 0;
    }
    partitioned_city();nested_city_tails();skater_replay_windings();
    assert(argc==3 || argc==5);LevelShadow s={0};assert(!level_shadow_load_reference(&s,argv[1],argv[2],1,1));
    assert(s.shared_city_first==51 && s.shared_city_second==81);
    unsigned first=s.placements[51].sector,second=s.placements[81].sector;assert(first==23 && second==26);
    const ShadowCityPlacement *p=s.placements+51;const ShadowCityModel *m=s.models+p->model;
    float center[3];shadow_point(center,p->matrix,m->center);
    /* The Shibuya follow camera uses a 417.087 focal distance on the
       original 480-high viewport, before scaling to the PSP screen. */
    m_perspective(projection,2.f*atanf(240.f/417.087f),480.f/272.f,8.f,6000.f);
    ShadowCityVisibility vis={.sectors=63,.restricted=1,.use_range=1,.ahead=1250,.radius=1750};
    if(argc==5) {
        FILE *file=fopen(argv[3],"rb");unsigned masks[63][4];assert(file && !fseek(file,32,SEEK_SET) && fread(masks,16,63,file)==63);fclose(file);
        file=fopen(argv[4],"r");char line[256];assert(file && fgets(line,sizeof line,file));
        while(fgets(line,sizeof line,file)) {
            float eye[3];unsigned sector,loc;assert(sscanf(line,"%u,%u,%f,%f,%f",&sector,&loc,eye,eye+1,eye+2)==5);
            if((masks[sector][0]&(1u<<first)) && (masks[sector][0]&(1u<<second))){
                memcpy(vis.mask,masks[sector],16);eye[1]+=11;check(&s,eye,center,vis,0);
            }
        }
        fclose(file);assert(views==12 && winding_views==views);
    }else{
        vis.mask[0]=(1u<<first)|(1u<<second);
        /* Isolate the pair when comparing a held single-sector capture to
           a freshly eligible owner. Unrelated newly visible objects would
           normally wait for the next city refresh. */
        ShadowCityPlacement pair[2]={s.placements[51],s.placements[81]};
        ShadowCityHeader header=*s.city;header.placements=2;
        LevelShadow isolated=s;isolated.city=&header;isolated.placements=pair;isolated.city_prepared=NULL;
        isolated.shared_city_first=0;isolated.shared_city_second=1;
        for(unsigned i=0;i<4;i++){
            float eye[3]={center[0]+(i&1?-90.f:90.f),center[1]+22.f,center[2]+(i&2?-140.f:140.f)};
            check(i?&s:&isolated,eye,center,vis,i==0);
        }
        assert(winding_views && savings);
        /* The narrower lens clips enough new vertices to exceed the winding
           scratch buffer. Both passes must still match independent owners. */
        unsigned optimized=winding_views;
        float eye[3]={center[0]+90.f,center[1]+22.f,center[2]+140.f};
        m_perspective(projection,2.f*atanf(136.f/536.f),480.f/272.f,8.f,6000.f);
        check(&isolated,eye,center,vis,1);
        assert(winding_views==optimized);
    }
    assert(savings);printf("shared city raw stencil and shading matched in %u world/receiver comparisons\n",compared);
    level_shadow_free(&s);
    assert(!level_shadow_load_for_wall_bake(&s,argv[1],argv[2],1));
    level_shadow_finish_city(&s);
    city_mesh_variants(&s);
    current_camera_city_variants(&s);
    level_shadow_free(&s);
    assert(!s.city_lods);
    level_shadow_free(&s);
}
