#define JGR_TRAFFIC_TEST 1
#define JGR_RENDER_ISOLATION 1
#define JGR_VIEW_CAPTURE 1
#define JGR_FPS_LOGGING 1
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main
#include "traffic_draw.c"
static unsigned word_at(const unsigned char *p){unsigned v;memcpy(&v,p,4);return v;}
static void bypass(Chars *c,PathWorld *w)
{
    PathWorld *before=malloc(sizeof *before);assert(before);memcpy(before,w,sizeof *before);
    TrafficDrawProfile old,after;traffic_draw_totals(&old);
    chars_frame_begin();record_reset();traffic_draw_probe_select(ISO_TRAFFIC_BYPASS);traffic_draw_probe_reset();
    c->drawn_tris=123;traffic_draw_world(c,w,NULL,NULL);traffic_draw_totals(&after);
    TrafficDrawProbe proof;traffic_draw_probe_snapshot(&proof);
    assert(proof.mode==ISO_TRAFFIC_BYPASS && proof.calls==1 && proof.skipped==1);
    assert(proof.world_tick==w->clock && proof.active==w->count && !proof.submitted_calls);
    assert(!test_gu_calls && !draw_calls && !gu_used && !c->drawn_tris);
    assert(!memcmp(&old,&after,sizeof old) && !memcmp(before,w,sizeof *before));
    chars_frame_end();traffic_draw_probe_select(0);free(before);
}
int main(int argc,char **argv)
{
    Fixture f;Chars c={0};synthetic(&c,&f);
    PathWorld *w=calloc(1,sizeof *w);assert(w);w->count=18;w->clock=321;
    /* No usable route source: skipping must happen before even reading it. */
    bypass(&c,w);forget_packets(&c);
    for(int file=1;file<argc;file++) {
        c=(Chars){0};load(&c,argv[file]);
        char filename[1024];assert(strlen(argv[file])<sizeof filename-1);strcpy(filename,argv[file]);strcpy(strrchr(filename,'.'),".bin");
        FILE *input=fopen(filename,"rb");assert(input);fseek(input,0,SEEK_END);long size=ftell(input);rewind(input);
        unsigned char *data=malloc(size);assert(data && fread(data,1,size,input)==(size_t)size);fclose(input);
        assert(!memcmp(data,"PTH1",4));unsigned at=word_at(data+20),image=word_at(data+24),motion=0;
        for(unsigned i=0;i<word_at(data+12) && !motion;i++)motion=word_at(data+at+i*16+4);
        assert(motion);memset(w,0,sizeof *w);w->clock=600;w->count=3;
        w->source=(Scene){.image=data+image,.length=word_at(data+28),.base=0x10000000u};
        for(unsigned i=0;i<3;i++){w->order[i]=i;w->slots[i].steps=1;w->slots[i].motion=motion;
            w->slots[i].model[0]=w->slots[i].model[1]=i;w->slots[i].near_model=!(i&1);w->slots[i].task.frame=17.25f;}
        uint64_t hash=0;unsigned triangles=0,calls=0;
        for(unsigned repeat=0;repeat<2;repeat++) {
            chars_frame_begin();record_reset();traffic_draw_probe_reset();traffic_draw_world(&c,w,NULL,NULL);
            assert(draw_calls && c.drawn_tris && traffic_probe.calls==1 && !traffic_probe.skipped);
            if(!repeat){hash=draw_hash;triangles=c.drawn_tris;calls=draw_calls;}
            else assert(hash==draw_hash && triangles==(unsigned)c.drawn_tris && calls==draw_calls);
            chars_frame_end();if(!repeat)bypass(&c,w);
        }
        forget_packets(&c);free(c.base);free(data);
    }
    free(w);puts("traffic bypass checks passed: no pose/allocation/GU work, PathWorld unchanged, normal geometry restored");
}
