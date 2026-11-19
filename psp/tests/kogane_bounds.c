/* Actual Kogane geometry, hierarchy and zone tables; no private payload. */
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "kogane_house.c"
float house_lod_distance2;
HouseType house_types[9];HouseBox house_boxes[10];
HousePlacement house_placements[39];float house_lights[114][8];
#include "kogane_bounds_reference.inc"
float player_fsca_sin(int a)
{unsigned angle=(unsigned)a&65535u;return angle%16384 ? sinf(angle*(6.2831853071795864769f/65536.f)):(float[]){0,1,0,-1}[angle/16384];}
static void read_part(const char *path,unsigned offset,void *out,size_t bytes)
{FILE *f=fopen(path,"rb");assert(f && !fseek(f,offset,SEEK_SET) && fread(out,1,bytes,f)==bytes);fclose(f);}
static void activate(KoganeHouse *h,const char *path,unsigned sector)
{
    FILE *f=fopen(path,"rb");assert(f);unsigned head[9];assert(fread(head,4,9,f)==9 && !memcmp(head,"ZON1",4));
    for(unsigned i=0;i<head[2];i++){unsigned r[10];assert(fread(r,4,10,f)==10);assert(!fseek(f,(r[8]+r[9])*144,SEEK_CUR));}
    int nearby[256]={0};assert(sector<256);nearby[sector]=1;
    for(unsigned i=0;i<head[1];i++) {
        unsigned n;assert(fread(&n,4,1,f)==1 && n<=256);
        for(unsigned j=0;j<n;j++){unsigned z;assert(fread(&z,4,1,f)==1 && z<256);if(i==sector)nearby[z]=1;}
    }
    fclose(f);h->sector=sector;
    for(unsigned i=0;i<HOUSE_COUNT;i++)h->objects[i].active=nearby[house_placements[i].sector];
}
static void view_planes(const float eye[3],float yaw,float pitch,float planes[6][4],float forward[3])
{
    float right[3]={cosf(yaw),0,-sinf(yaw)},up[3];
    forward[0]=sinf(yaw)*cosf(pitch);forward[1]=sinf(pitch);forward[2]=cosf(yaw)*cosf(pitch);
    up[0]=-sinf(yaw)*sinf(pitch);up[1]=cosf(pitch);up[2]=-cosf(yaw)*sinf(pitch);
    float vertical=240.f/450.f,horizontal=vertical*480.f/272.f;
    for(unsigned p=0;p<6;p++) {
        for(unsigned k=0;k<3;k++)planes[p][k]=p<2 ? horizontal*forward[k]+(p ? -1:1)*right[k]:
            p<4 ? vertical*forward[k]+(p==3 ? -1:1)*up[k]:(p==5 ? -1:1)*forward[k];
        planes[p][3]=p==4 ? -1.f:p==5 ? 3000.f:0;
        for(unsigned k=0;k<3;k++)planes[p][3]-=planes[p][k]*eye[k];
    }
}
static void check_bound(Chars *c,unsigned ci,const float root[16],const CharBindBound *bound)
{
    const JgcChar *ch=c->chars+ci;
    float mats[28][16];assert(ch->nbones<=28);
    prepare_hierarchy(c,ci,root,NULL,-1,0,-1,0,0,-1,0,0,mats,0);
    unsigned found=0;
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        const JgcBone *bone=c->bones+ch->bone0+bi;
        for(unsigned j=bone->batch0;j<bone->batch0+bone->nbatch;j++) {
            const JgcBatch *b=c->batch+j;const unsigned char *v=chars_batch_vertices(c,b);
            for(unsigned k=0;k<b->n_vert;k++) {
                const SkinVert *src=(const SkinVert *)(v+k*c->vert_stride);
                const float *m=mats[src->bone<ch->nbones ? src->bone:0];found=1;
                for(unsigned a=0;a<3;a++) {
                    float x=m[a*4]*src->x+m[a*4+1]*src->y+m[a*4+2]*src->z+m[a*4+3];
                    assert(bound->valid && x>=bound->low[a] && x<=bound->high[a]);
                }
            }
        }
    }
    assert(!!bound->valid==!!found);
}
static void synthetic_checks(void)
{
    Fixture f;Chars c={0};synthetic(&c,&f);float root[16];m_ident(root);
    f.model[0].nbones=4;f.bone[1].parent=0;f.bone[1].pos[0]=10;
    f.bone[2].parent=1;f.bone[2].scl[0]=2;f.vertices[0].bone=2; /* batch owner differs from its submitting node */
    f.vertices[1].bone=600; /* same invalid-owner fallback as skin_batch */
    CharBindBound b;chars_bind_bound_prepare(&c,0,root,&b);check_bound(&c,0,root,&b);
    f.bone[1].parent=3;chars_bind_bound_prepare(&c,0,root,&b);assert(!b.valid);
    f.bone[1].parent=0;f.vertices[0].x=NAN;chars_bind_bound_prepare(&c,0,root,&b);assert(!b.valid);
    float planes[6][4]={{0,0,0,-100}};assert(chars_bind_bound_visible(&b,planes,0));
}
#ifndef JGR_KOGANE_FIXTURE_NO_MAIN
#if JGR_SAVINGS_PROBE
static unsigned fixture_savings_mode;
unsigned savings_probe_mode(void){return fixture_savings_mode;}
#endif

static void check_window_openings(KoganeHouse *h,const char *zones)
{
    const float eye[3]={-337,280,618},forward[3]={0,0,-1};
    const float outside[6][4]={{1,0,0,-1000}};
    unsigned windows=0;
    assert(!kogane_house_needs_window_openings(NULL,eye,forward,NULL,NULL,NULL));
    activate(h,zones,89);
    for(unsigned i=0;i<HOUSE_COUNT;i++) {
        const HousePlacement *p=house_placements+i;
        if(!h->objects[i].active)continue;
        /* Admit this placement only. A steep view disables the pickup
           wedge while retaining the original task circle. */
        ObjectView view={.valid=1,.fy=1,.cx=p->position[0],.cz=p->position[2],.radius2=1.f};
        int window=house_types[p->type].type==18 && p->sector==86;
        HouseObject *o=h->objects+i;
        o->state=(HouseState){.mirror=1};
        chars_frame_begin();
        assert(kogane_house_needs_window_openings(h,eye,forward,outside,&view,&view)==window);
        /* Screening an intact window by its mesh bounds still leaves the
           opening visible. The masonry is selected at building granularity. */
        if(window)assert(!h->draw_count);
        chars_frame_end();
        if(!window)continue;
        windows++;
        unsigned frames=house_types[p->type].frames;
        o->state.contact=1;
        assert(house_state_tick(&o->state,18,frames,0,0) && o->state.phase==1);
        for(unsigned phase=1;phase<=2;phase++) {
            HouseState before=o->state;
            chars_frame_begin();
            assert(kogane_house_needs_window_openings(h,eye,forward,NULL,&view,&view));
            assert(h->draw_count==1 && h->draw_order[0]==i);
            assert(!memcmp(&before,&o->state,sizeof before));
            chars_frame_end();
            if(phase==1) {
                for(unsigned f=0;f<frames;f++)house_state_tick(&o->state,18,frames,0,0);
                assert(o->state.phase==2);
            }
        }
    }
    assert(windows==6);
    ObjectView distant={.valid=1,.fy=1,.cx=5000,.cz=5000,.radius2=1.f};
    chars_frame_begin();assert(!kogane_house_needs_window_openings(h,eye,forward,NULL,&distant,&distant));
    chars_frame_end();
    activate(h,zones,1);
    chars_frame_begin();assert(!kogane_house_needs_window_openings(h,eye,forward,NULL,NULL,NULL));
    chars_frame_end();
    activate(h,zones,89);
#if JGR_SAVINGS_PROBE
    fixture_savings_mode=SAVINGS_NO_HOUSES;
    chars_frame_begin();assert(!kogane_house_needs_window_openings(h,eye,forward,NULL,NULL,NULL));
    chars_frame_end();fixture_savings_mode=SAVINGS_NORMAL;
#endif
    chars_frame_begin();
    assert(kogane_house_needs_window_openings(h,eye,forward,NULL,NULL,NULL));chars_frame_end();
}

int main(int argc,char **argv)
{
    house_cadence_enabled=0;
    chars_material_fast_mode(0); /* Isolate the earlier whole-object gate. */
    synthetic_checks();if(argc==1){puts("Kogane bounds checks passed (synthetic only)");return 0;}assert(argc==4);
    KoganeHouse *h=calloc(1,sizeof *h);assert(h);load(&h->models,argv[1]);
    prepare_render_bounds(&h->models);prepare_batch_owners(&h->models);
    FILE *bank=fopen(argv[1],"rb");assert(bank);fseek(bank,0,SEEK_END);prepare_motion_bounds(&h->models,ftell(bank));fclose(bank);
    read_part(argv[2],128,&house_lod_distance2,sizeof house_lod_distance2);
    read_part(argv[2],144,house_types,sizeof house_types);read_part(argv[2],336,house_boxes,sizeof house_boxes);
    read_part(argv[2],1424,house_placements,sizeof house_placements);read_part(argv[2],2832,house_lights,sizeof house_lights);
    for(unsigned i=0;i<HOUSE_COUNT;i++) {
        HouseObject *o=h->objects+i;const HousePlacement *p=house_placements+i;m_ident(o->root);
        source_trs_apply(p->position,p->angles,(float[3]){1,1,1},o->root,player_fsca_sin);
        for(unsigned lod=0;lod<2;lod++) {
            chars_bind_bound_prepare(&h->models,p->type*2+lod,o->root,o->bind_bound+lod);
            check_bound(&h->models,p->type*2+lod,o->root,o->bind_bound+lod);
        }
    }
    check_window_openings(h,argv[3]);
    unsigned total_before=0,total_after=0,rejected=0;
    for(unsigned frame=0;frame<240;frame++) {
        /* First view uses the upper-area capture's eye/heading. Sweep moving
           cameras, all sectors, both LODs, mirrored/open/broken/return poses. */
        activate(h,argv[3],frame<60 ? 26:frame%114);
        float eye[3]={-69.62f,178.f,386.90f},planes[6][4],forward[3];
        float yaw=atan2f(-.9957f,.0097f),pitch=-.092f;
        if(frame){eye[0]+=sinf(frame*.13f)*250;eye[1]+=cosf(frame*.17f)*100;eye[2]+=sinf(frame*.23f)*250;yaw+=frame*.063f;pitch+=sinf(frame*.051f)*.6f;}
        view_planes(eye,yaw,pitch,planes,forward);
        for(unsigned i=0;i<HOUSE_COUNT;i++) {
            HouseObject *o=h->objects+i;unsigned kind=house_placements[i].type;
            o->state=(HouseState){.mirror=1};
            if(frame>=80 && frame<180){o->state.phase=1+frame%3;o->state.frame=frame%house_types[kind].frames;o->state.mirror=frame&1 ? -1:1;}
            if(frame==200)o->state.mirror=-1; /* uncertain closed state bypasses gate */
        }
        uint64_t expected=0;unsigned bones[2],calls[2],before[6],after[6];chars_prop_bounds_totals(before);
        for(unsigned mode=0;mode<2;mode++) {
            record_reset();chars_frame_begin();chars_static_props_mode(1);chars_prop_bounds_mode(1);
            forget_preparation(&h->models);
            unsigned start=preparation_profile.built_bones+preparation_profile.reused_bones;
            for(unsigned pass=0;pass<2;pass++) {
                if(mode)kogane_house_draw(h,eye,forward,planes,NULL,NULL,pass);
                else kogane_house_draw_reference(h,eye,forward,planes,NULL,NULL,pass);
            }
            bones[mode]=preparation_profile.built_bones+preparation_profile.reused_bones-start;calls[mode]=test_gu_calls;
            float root[16];m_ident(root);chars_draw_material_bind_clipped(&h->models,0,root,0,NULL);
            chars_frame_end();if(!mode)expected=draw_hash;
            else if(draw_hash!=expected){fprintf(stderr,"Kogane draw mismatch frame=%u\n",frame);abort();}
        }
        chars_prop_bounds_totals(after);rejected+=after[1]-before[1];
        assert(bones[1]<=bones[0]);total_before+=bones[0];total_after+=bones[1];
        if(!frame)printf("upper-area camera: bone visits=%u->%u GU calls=%u->%u rejected assemblies/passes=%u\n",bones[0],bones[1],calls[0],calls[1],after[1]-before[1]);
    }
    assert(rejected && total_after<total_before);
    forget_packets(&h->models);forget_preparation(&h->models);
    owner_storage_bytes-=h->models.batch_owner_bytes;free(h->models.batch_owner_offsets);
    free(h->models.render_radius);free(h->models.motion_radius);free(h->models.base);free(h);
    printf("Kogane bounds checks passed: 240 moving/animated views, identical geometry/state; bone visits=%u->%u, rejected=%u\n",total_before,total_after,rejected);
    return 0;
}
#endif
