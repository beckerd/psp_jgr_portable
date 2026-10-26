#define JGR_RIVAL_TEST 1
#define JGR_RENDER_ISOLATION 1
#define JGR_CITY_SUBMISSION 1
#define JGR_VIEW_CAPTURE 1
#define JGR_FPS_LOGGING 1
#define JGR_TEST_GE_SUBMIT 1
static void sceGuSendCommandi(unsigned,unsigned);
static int sceGuCallList(const void *);
#define main actor_equivalence_main
#include "actor_render.c"
#undef main
#include "../src/rival_probe.c"
#include "../src/ge_submit.c"
static unsigned last_opcode,last_value;
static void sceGuSendCommandi(unsigned op,unsigned value){last_opcode=op;last_value=value;}
static int sceGuCallList(const void *list){assert(list);return 0;}
int main(void)
{
    unsigned char pixels[2048]={0};float radius=4,root[16];m_ident(root);
    JgcHeader h={.magic="JGC2",.n_chars=1,.n_bones=1,.n_batches=1,.n_verts=3,.n_idx=3,.n_tex=1};
    JgcChar model={.nbones=1};JgcTex texture={.w=32,.h=16,.off_pix=1024};
    JgcBone bone={.parent=-1,.scl={1,1,1},.nbatch=1};JgcBatch batch={.n_vert=3,.n_idx=3};
    SkinVert vertices[3]={0};unsigned short indices[3]={0,1,2};
    Chars c={.h=&h,.chars=&model,.bones=&bone,.batch=&batch,.tex=&texture,.base=pixels,
        .verts=(void *)vertices,.idx=indices,.vert_stride=28,.render_radius=&radius};
    for(unsigned off=0;off<2;off++) {
        rival_probe_select(off ? ISO_RIVAL_COMMANDS:0);ge_submit_reset();chars_frame_begin();record_reset();
        assert(chars_actor_me_prepare(&c,&c,0,root,0,0));chars_actor_me_kick();
        ActorMeEntry *e=actor_me_job.entry;unsigned serial=chars_posed_serial(),tris=c.drawn_tris;
        unsigned original=e->commands[0];float expected[16];memcpy(expected,e->mats[0],64);
        rival_probe_begin(4,0,18,0);assert(chars_actor_me_draw(&c,&c,0,root,0,0));rival_probe_end(1);
        assert(chars_posed_serial()==serial+1 && !memcmp(posed_mats,expected,64));
        assert(c.drawn_tris==tris+1 && e->commands[0]==original && e->words>1);
        assert(last_opcode==0x0a && last_value==((uintptr_t)(off ? empty_list:e->commands)&0xffffffu));
        RivalProbeFrame r;rival_probe_snapshot(&r);
        assert(r.count==1 && r.actor[0].handled && r.actor[0].calls==1 && r.actor[0].blocked_calls==off);
        assert(r.actor[0].words==e->words && r.actor[0].batches==1 && r.actor[0].vertices==3 && r.actor[0].triangles==1);
        assert(!gu.enabled[GU_TEXTURE_2D] && !gu.enabled[GU_ALPHA_TEST] && gu.frontface==GU_CW);
        assert(rival_probe_call(e->commands)==e->commands); /* following native pedestrian unaffected */
        chars_frame_end();
    }
    forget_packets(&c);
    puts("rival actor checks passed: real ME preparation/poses/counters/state restored; only nested GPU packet replaced");
}
