/* Reuse the recording renderer, synthetic bank and real-bank loader. */
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "shibuya_gates.c"
BarrierPlacement barrier_placements[6];
ColTri barrier_collision[10];
#include "material_reference.inc"
static unsigned pass_cases,empty_cases,empty_bones;
static uint64_t material_run(Chars *c,int ci,int pass,float alpha,int reference,int posed,unsigned *bones)
{
    float root[16];m_ident(root);CharPose pose[64];const JgcChar *ch=c->chars+ci;
    assert(ch->nbones<=64);
    for(unsigned b=0;b<ch->nbones;b++)chars_sample_pose(c,ch,-1,0,b,pose+b);
    record_reset();chars_frame_begin();chars_world_frustum(NULL);chars_material_cache_scope(NULL,0);
    CharPreparationProfile before=preparation_profile;
    if(reference)material_reference(c,ci,root,posed ? pose:NULL,0,17,alpha,NULL,pass);
    else chars_draw_material_pass(c,ci,root,posed ? pose:NULL,0,17,alpha,NULL,pass);
    *bones=preparation_profile.built_bones+preparation_profile.reused_bones-before.built_bones-before.reused_bones;
    /* Empty passes intentionally leave GU state untouched. The next full
       draw must still establish all of its state, including dirty input. */
    if(!reference && pass>=0) {
        DrawPlan *plan=draw_plan_get(c,ci,alpha<1.f ? 3:2);
        if(!material_plan_has_pass(c,ci,alpha<1.f ? 3:2,pass,plan))assert(!*bones && !test_gu_calls && !draw_calls);
    }
    chars_draw_material_pass(c,ci,root,NULL,0,3,1.f,NULL,-1);
    chars_frame_end();return draw_hash;
}
static void check_passes(Chars *c)
{
    for(unsigned ci=0;ci<c->h->n_chars;ci++)for(int cached=0;cached<2;cached++) {
        chars_draw_plan_mode(cached);
        for(int pass=0;pass<2;pass++) {
            int present=0;const JgcChar *ch=c->chars+ci;
            for(unsigned i=0;i<ch->nbones;i++) {
                const JgcBone *b=c->bones+ch->bone0+i;
                for(unsigned j=b->batch0;j<b->batch0+b->nbatch;j++)present|=(c->batch[j].flags&1)==(unsigned)pass;
            }
            assert(chars_material_pass_present(c,ci,pass)==present);
            for(int fade=0;fade<2;fade++)for(int posed=0;posed<2;posed++) {
                unsigned before,after;float alpha=fade ? .4f:1.f;
                uint64_t a=material_run(c,ci,pass,alpha,1,posed,&before);
                uint64_t b=material_run(c,ci,pass,alpha,0,posed,&after);
                assert(a==b && after<=before);pass_cases++;
                if(after<before){empty_cases++;empty_bones+=before-after;}
            }
        }
    }
    chars_draw_plan_mode(1);
}
static uint64_t barrier_run(ShibuyaGates *g,unsigned frame,int cached)
{
    record_reset();chars_frame_begin();chars_material_cache_mode(cached);
    chars_static_props_mode(cached);
    const float eye[3]={0,0,-100},forward[3]={frame&1 ? 1.f:-1.f,0,1};
    float planes[6][4]={{1,0,0,500},{-1,0,0,500},{0,1,0,500},{0,-1,0,500},{0,0,1,500},{0,0,-1,500}};
    if(frame%3==0)planes[0][3]=0; /* view changes must not cache clipped output */
    for(int pass=0;pass<2;pass++)shibuya_gates_draw(g,eye,forward,planes,NULL,pass);
    assert(!material_cache_instance);chars_frame_end();return draw_hash;
}
static void check_barriers(Chars *models)
{
    ShibuyaGates *g=calloc(1,sizeof *g);assert(g);g->model=*models;
    for(unsigned i=0;i<6;i++) {
        Barrier *b=g->barriers+i;m_ident(b->root);b->root[3]=i*13.f;b->root[11]=i*5.f;
        memcpy(barrier_placements[i].position,(float[3]){i*13.f,0,i*5.f},12);
    }
    unsigned hits=material_cache_profile.hits;
    for(unsigned frame=0;frame<70;frame++) {
        for(unsigned i=0;i<6;i++) {
            Barrier *b=g->barriers+i;b->active=!(frame==12 && i==1);
            b->phase=frame>=5 && frame<55;b->frame=b->phase ? frame-5:0;
        }
        uint64_t a=barrier_run(g,frame,0),b=barrier_run(g,frame,1);assert(a==b);
        if(frame==59) {
            /* Same bank/owner address is safe after release invalidation,
               even when a replacement set supplies different roots. */
            forget_packets(&g->model);
            for(unsigned i=0;i<6;i++)g->barriers[i].root[3]+=7;
        }
    }
    assert(material_cache_profile.hits>hits);
    printf("idle barrier cache hits=%u; 70 reaction/reset/view frames equivalent\n",material_cache_profile.hits-hits);
    forget_packets(&g->model);free(g);chars_material_cache_mode(1);
}
static void check_resident_lifetime(void)
{
    /* A submitted pointer must survive arena exhaustion, owner invalidation,
       and a new revision until the simulated GE completion fence. */
    memset(material_cache_entries,0,sizeof material_cache_entries);
    memset(material_cache_buckets,0,sizeof material_cache_buckets);
    memset(material_cache_flags,0,sizeof material_cache_flags);
    material_cache_cursor=material_cache_victim=0;material_cache_frame_end();
    JgcHeader h={.n_batches=1};JgcBatch b={.n_vert=128,.n_idx=3,.flags=0x1000};
    Chars c={.h=&h,.batch=&b,.vert_stride=40};unsigned owners[10]={0};
    const unsigned counts[8]={62,10,4,137,221,350,113,127}; /* exactly 1024, unaligned spans */
    DrawVert data[350],saved[8][350];const DrawVert *submitted[8];
    const CharLight light={{-1,-.71f,-1},.95f,.47f,{0xffffffffu,0},0};
    chars_scene_lighting(&light,NULL);chars_material_cache_mode(1);chars_static_props_mode(1);
    chars_frame_begin();material_cache_readonly=1;
    for(unsigned i=0;i<8;i++) {
        b.n_vert=counts[i];
        for(unsigned k=0;k<350;k++)data[k]=(DrawVert){.color=0xff000000u+i,.x=(float)k};
        chars_material_cache_scope(owners+i,1);MaterialCacheEntry *e=material_cache_lookup(&c,&b);
        assert(e && !e->bank && material_cache_store(e,&c,&b,data));
        submitted[i]=material_cache_resident(e,0);assert(submitted[i]);memcpy(saved[i],submitted[i],counts[i]*sizeof *data);
    }
    b.n_vert=counts[0];
    chars_material_cache_scope(owners,2);MaterialCacheEntry *next=material_cache_lookup(&c,&b);
    assert(next && !next->bank && !material_cache_store(next,&c,&b,data));
    chars_material_cache_scope(owners,1);MaterialCacheEntry *original=material_cache_lookup(&c,&b);
    assert(original && original->bank && material_cache_resident(original,1)==submitted[0]);
    forget_material_cache(&c);
    chars_material_cache_scope(owners+8,1);next=material_cache_lookup(&c,&b);
    assert(next && !material_cache_store(next,&c,&b,data));
    for(unsigned i=0;i<8;i++)assert(!memcmp(submitted[i],saved[i],counts[i]*sizeof *data));
    chars_frame_end(); /* only this fence makes those ranges writable */
    next=material_cache_lookup(&c,&b);assert(next && material_cache_store(next,&c,&b,data));
    material_cache_readonly=0;chars_material_cache_scope(NULL,0);chars_scene_lighting(NULL,NULL);forget_material_cache(&c);
    puts("resident vertices survived capacity pressure, revision changes and invalidation until the GE fence");
}
static unsigned space_reference(unsigned count)
{
    for(unsigned pass=0;pass<2;pass++) {
        unsigned run=0;
        for(unsigned at=pass ? 0:material_cache_cursor;at<MATERIAL_CACHE_VERTICES;at++) {
            if(material_cache_pins[at/32]&(1u<<(at%32)))run=0;else run++;
            if(run==count)return at+1-count;
        }
        if(!material_cache_cursor)break;
    }
    return MATERIAL_CACHE_VERTICES;
}
static void check_space_search(void)
{
    unsigned seed=71;
    for(unsigned frame=0;frame<200;frame++) {
        material_cache_frame_end();
        for(unsigned draw=0;draw<100;draw++) {
            seed=seed*1664525u+1013904223u;
            unsigned count=1+seed%1024;
            material_cache_cursor=(seed>>12)%1025;
            /* Occupancy can only increase between fences, even if an
               owner's retained entry is invalidated in the meantime. */
            for(unsigned i=0;i<32;i++) {
                seed=seed*1664525u+1013904223u;
                material_cache_pins[(seed>>10)%32]|=1u<<(seed%32);
            }
            unsigned expected=space_reference(count);
            assert(material_cache_space(count)==expected);
            assert(material_cache_space(1)==space_reference(1));
        }
    }
    material_cache_frame_end();material_cache_cursor=1024;
    memset(material_cache_pins,0xff,sizeof material_cache_pins);
    unsigned start=test_cache_walks;
    assert(material_cache_space(20)==1024 && test_cache_walks-start==32);
    start=test_cache_walks;
    for(unsigned i=20;i<=1024;i++)assert(material_cache_space(i)==1024);
    assert(test_cache_walks==start); /* no repeated full-cache searches */
    material_cache_frame_end();assert(material_cache_space(1024)==0);
    /* Failure for a large request must still allow a smaller cross-word hole. */
    memset(material_cache_pins,0xff,sizeof material_cache_pins);
    for(unsigned i=29;i<37;i++)material_cache_pins[i/32]&=~(1u<<(i%32));
    assert(material_cache_space(9)==1024 && material_cache_space(8)==29);
    material_cache_frame_end();
    puts("cache allocator: 40,000 fragmented/cursor comparisons; full cache 32 word visits, repeated misses zero");
}
static void check_resident_revisions(Chars *c)
{
    unsigned owners[16]={0};assert(c->h->n_chars<=16);
    for(unsigned frame=0;frame<12;frame++) {
        unsigned revision=frame/3+1;
        CharLight light={{-1,-.71f,-1},.95f,.3f+revision*.04f,{0xffffffffu,0},0};
        uint64_t reference=0;
        for(unsigned mode=0;mode<2;mode++) {
            record_reset();chars_frame_begin();chars_world_frustum(NULL);chars_scene_lighting(&light,NULL);
            chars_material_cache_mode(mode);chars_static_props_mode(mode);
            for(unsigned ci=0;ci<c->h->n_chars;ci++) {
                float root[16];m_ident(root);root[3]=ci*13.f+revision*3.f;root[10]=revision&1 ? 1:-1;
                CharPose pose[64];const JgcChar *ch=c->chars+ci;assert(ch->nbones<=64);
                for(unsigned k=0;k<ch->nbones;k++)chars_sample_pose(c,ch,-1,0,k,pose+k);
                chars_material_cache_scope(mode ? owners+ci:NULL,revision);
                /* A fade must modify scratch, leaving the retained opaque
                   colours intact when the following frame returns to alpha 1. */
                chars_draw_material_pass(c,ci,root,pose,-1,0,frame%3==1 ? .4f:1.f,NULL,-1);
            }
            chars_frame_end();chars_material_cache_scope(NULL,0);chars_scene_lighting(NULL,NULL);
            if(!mode)reference=draw_hash;else assert(draw_hash==reference);
        }
    }
    forget_material_cache(c);chars_material_cache_mode(1);chars_static_props_mode(1);
}
int main(int argc,char **argv)
{
    check_space_search();
    check_resident_lifetime();
    Fixture f;Chars c={0};synthetic(&c,&f);
    f.batch[1].flags=1;f.batch[2].n_idx=0;f.bone[3].nbatch=0;
    check_passes(&c);forget_packets(&c);
    for(int i=1;i<argc;i++) {
        c=(Chars){0};load(&c,argv[i]);check_passes(&c);
        if(i==1)check_barriers(&c);
        if(i==1 || i==argc-1)check_resident_revisions(&c);
        forget_packets(&c);free(c.base);
    }
    assert(empty_cases && empty_bones);
    printf("animated pass cases=%u empty=%u avoided_bone_visits=%u\n",pass_cases,empty_cases,empty_bones);
    puts("animated prop rejection/cache checks passed");return 0;
}
