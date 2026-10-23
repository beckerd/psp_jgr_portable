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
    const float eye[3]={0,0,-100},forward[3]={frame&1 ? 1.f:-1.f,0,1};
    float planes[6][4]={{1,0,0,500},{-1,0,0,500},{0,1,0,500},{0,-1,0,500},{0,0,1,500},{0,0,-1,500}};
    if(frame%3==0)planes[0][3]=0; /* view changes must not cache clipped output */
    for(int pass=0;pass<2;pass++)shibuya_gates_draw(g,eye,forward,planes,pass);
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
int main(int argc,char **argv)
{
    Fixture f;Chars c={0};synthetic(&c,&f);
    f.batch[1].flags=1;f.batch[2].n_idx=0;f.bone[3].nbatch=0;
    check_passes(&c);forget_packets(&c);
    for(int i=1;i<argc;i++) {
        c=(Chars){0};load(&c,argv[i]);check_passes(&c);
        if(i==1)check_barriers(&c);
        forget_packets(&c);free(c.base);
    }
    assert(empty_cases && empty_bones);
    printf("animated pass cases=%u empty=%u avoided_bone_visits=%u\n",pass_cases,empty_cases,empty_bones);
    puts("animated prop rejection/cache checks passed");return 0;
}
