/* Compare the traffic-owned pose batch with its original uncached path. */
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "traffic_draw.c"

static void check_distance(Chars *c)
{
    ObjectView view={.valid=1,.fz=1,.horizontal=1,.tangent=1,.cz=800,.radius2=1200*1200};
    assert(traffic_distance_visible(&view,(float[3]){0,0,700},0));
    assert(!traffic_distance_visible(&view,(float[3]){0,0,700.1f},0));
    assert(traffic_distance_visible(&view,(float[3]){420,560,0},0));
    assert(!traffic_distance_visible(&view,(float[3]){420,561,0},0));
    assert(traffic_distance_visible(&view,(float[3]){0,0,2000},1));
    assert(traffic_distance_visible(NULL,(float[3]){0,0,2000},0));
    assert(traffic_distance_visible(&view,(float[3]){NAN,0,2000},0));
    PathWorld *w=calloc(1,sizeof *w);assert(w);
    w->count=1;w->slots[0].steps=1;w->slots[0].task.pos[2]=750;
    /* This source has no animation data. The cap must reject the car before
       even trying to prepare a pose or opening the GU batch. */
    TrafficDrawProfile before,after;traffic_draw_totals(&before);record_reset();
    traffic_draw_world(c,w,&view,NULL);traffic_draw_totals(&after);
    assert(after.distance_rejected==before.distance_rejected+1);
    assert(after.sample_prepares==before.sample_prepares && !test_gu_calls);
    view.valid=0;
    assert(traffic_distance_visible(&view,(float[3]){0,0,2000},0));
    free(w);
}

static void check_locals(Chars *c)
{
    unsigned before=traffic_reuse_profile.evicted;
    for(unsigned i=0;i<512;i++)for(unsigned step=0;step<3;step++) {
        CharPose p={.ev=i&63,.ang={(int)i*71,-(int)i*43,(int)i*113},
            .scl={i&1 ? -1.f:1.f,1.25f,i&2 ? 0.f:.5f},
            .pos={step ? step*17.f:-0.f,(float)step-12.f,(float)i+step}};
        float reference[16];node_matrix(reference,p.ev,p.pos,p.ang,p.scl);
        const float *cached=traffic_local_matrix(c,&p);
        assert(!memcmp(reference,cached,sizeof reference));
    }
    assert(traffic_reuse_profile.evicted>before);
    forget_packets(c);
    for(unsigned i=0;i<TRAFFIC_LOCAL_SLOTS;i++)assert(traffic_locals[i].bank!=c);
}

static uint64_t run_traffic(Chars *c,unsigned frame,int reuse,unsigned *calls)
{
    traffic_local_enabled=pose_batch_reuse_enabled=reuse;
    record_reset();chars_frame_begin();chars_world_frustum(NULL);
    float root[16];m_ident(root);
    /* Dirty incoming state and a different renderer after the batch verify
       both boundaries. Wheels animate; far children retain the bind pose. */
    sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CW);sceGuDisable(GU_TEXTURE_2D);
    chars_pose_batch_begin(c);
    for(unsigned car=0;car<c->h->n_chars*2;car++) {
        unsigned model=car%c->h->n_chars;const JgcChar *ch=c->chars+model;
        assert(ch->nbones<=64);CharPose pose[64];
        for(unsigned b=0;b<ch->nbones;b++) {
            chars_sample_pose(c,ch,-1,0,b,pose+b);
            if(!b) {
                pose[b].ev&=~1u;pose[b].pos[0]+=car*12.f+frame*.75f;
                pose[b].pos[2]+=frame*2.f;
                pose[b].ang[1]+=car%3*8192+(frame/5)*12;
            } else if(!(car&1))pose[b].ang[0]+=(int)frame*256;
        }
        if(car%7==3) {
            float reject[6][4]={{0,0,0,-100000}};
            chars_world_frustum(reject);chars_draw_one_pose(c,model,root,pose,-1,0,0);
            chars_world_frustum(NULL);
        } else chars_draw_one_pose(c,model,root,pose,-1,0,0);
    }
    chars_pose_batch_end();assert(!pose_batch_bank);
    *calls=test_gu_calls;
    chars_draw_one_xf(c,0,root,-1,0);
    chars_frame_end();return draw_hash;
}
static void check_traffic(Chars *c)
{
    unsigned saved=0,before=traffic_reuse_profile.reused;
    for(unsigned frame=0;frame<24;frame++) {
        unsigned old_calls,new_calls;
        uint64_t old=run_traffic(c,frame,0,&old_calls),now=run_traffic(c,frame,1,&new_calls);
        assert(old==now && new_calls<old_calls);saved+=old_calls-new_calls;
        if(frame==12)forget_packets(c); /* bank reload at the same address */
    }
    assert(traffic_reuse_profile.reused>before);
    printf("traffic models=%u frames=24 saved_GU_calls=%u local_reuses=%u output_equivalent=1\n",
        c->h->n_chars,saved,traffic_reuse_profile.reused-before);
    traffic_local_enabled=pose_batch_reuse_enabled=1;
}
static unsigned word_at(const unsigned char *p){unsigned v;memcpy(&v,p,4);return v;}
static void check_routes(Chars *c,const char *model_file)
{
    char filename[1024];assert(strlen(model_file)<sizeof filename-1);strcpy(filename,model_file);
    strcpy(strrchr(filename,'.'),".bin");FILE *f=fopen(filename,"rb");assert(f);
    fseek(f,0,SEEK_END);long length=ftell(f);rewind(f);unsigned char *data=malloc(length);
    assert(data && fread(data,1,length,f)==(size_t)length);fclose(f);assert(!memcmp(data,"PTH1",4));
    unsigned paths=word_at(data+12),at=word_at(data+20),image=word_at(data+24);
    PathWorld *w=calloc(1,sizeof *w);assert(w);
    w->source=(Scene){.image=data+image,.length=word_at(data+28),.base=0x10000000u};
    unsigned tested=0;
    for(unsigned path=0;path<paths;path++) {
        unsigned motion=word_at(data+at+path*16+4),frames=word_at(data+at+path*16+12);
        if(!motion || !frames)continue;
        for(unsigned frame=0;frame<12;frame++) {
            w->count=c->h->n_chars;assert(w->count<=64);
            for(unsigned i=0;i<w->count;i++) {
                w->order[i]=i;PathInstance *p=w->slots+i;
                p->motion=motion;p->steps=1;p->near_model=!(i&1);p->model[0]=p->model[1]=i;
                p->task.frame=fmodf(frame*37.25f,(float)frames);
            }
            uint64_t hashes[2];unsigned calls[2],draws[2];
            for(unsigned reuse=0;reuse<2;reuse++) {
                traffic_local_enabled=pose_batch_reuse_enabled=reuse;
                record_reset();chars_frame_begin();traffic_draw_world(c,w,NULL,NULL);
                chars_frame_end();hashes[reuse]=draw_hash;calls[reuse]=test_gu_calls;draws[reuse]=draw_calls;
            }
            assert(hashes[0]==hashes[1] && draws[0] && calls[1]<calls[0]);tested++;
        }
    }
    assert(tested || word_at(data+4)==6); /* Grind Square has no authored routes. */
    printf("traffic source route frames=%u output_equivalent=1\n",tested);
    free(w);free(data);traffic_local_enabled=pose_batch_reuse_enabled=1;
}
int main(int argc,char **argv)
{
    Fixture f;Chars c={0};synthetic(&c,&f);f.batch[1].flags=4|8;f.batch[2].flags=2;
    check_locals(&c);check_traffic(&c);check_distance(&c);forget_packets(&c);
    for(int i=1;i<argc;i++) {
        c=(Chars){0};load(&c,argv[i]);check_traffic(&c);check_routes(&c,argv[i]);forget_packets(&c);free(c.base);
    }
    puts("traffic rendering reuse checks passed");return 0;
}
