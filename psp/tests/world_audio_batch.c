/* Crowd sound batches (audio_world_batch) against one request at a time, on
   the real banks and mixer. The same scripted bursts run in two children of
   one process, once per request and once in batches, with mixing, world ticks,
   follow-up frames and (with the mixer worker) a burst while a mix is in
   flight. Tokens, every sound owner, channel and sequencer state and every
   output sample must agree; the batches must really have deferred starts. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../src/audio.c"
#if JGR_AUDIO_ME
static void in_flight(void);
#define AUDIO_ME_TEST_HOOK in_flight
#include "audio_me_transport_test.inc"
#endif
void stream_init(const char *p){(void)p;}
void stream_shutdown(void){}
unsigned stream_read_pcm(short (*out)[2],unsigned frames,unsigned *missing)
{(void)out;(void)frames;*missing=0;return 0;}

static int batched,stage,burst_in_flight;
static FILE *trace;
static unsigned crow,seq_programs[17],nseq,osb_programs[64],nosb,deferred,heard;
static unsigned held[512],nheld;
/* WORLD_BATCH_DEBUG=1 lists what each byte range of the trace holds. */
static const char *what="";static size_t traced;static int debug;
static void put(const void *p,size_t n)
{assert(fwrite(p,1,n,trace)==n);if(debug)fprintf(stderr,"%d %zu %zu %s\n",batched,traced,n,what);traced+=n;}
static void mark(unsigned tag){put(&tag,sizeof tag);}
static int atan_bam(float y,float x){return (int)lrintf(atan2f(y,x)*(32768.f/3.14159265f))&0xffff;}
static void dump_state(unsigned tag)
{
    what="tag";mark(tag);what="handles";
    for(unsigned i=0;i<WORLD_AUDIO_HANDLES;i++) {
        const WorldAudioHandle *h=world_audio+i;
        int f[8]={(int)h->token,(int)h->age,h->program,h->sequence,h->bank,h->channel,h->finished,h->pending};
        put(f,sizeof f);put(h->position,sizeof h->position);
    }
    what="channels";put(world_channels,sizeof world_channels);put(&world_next_channel,sizeof world_next_channel);
    unsigned c[5]={world_audio_serial,world_starts,world_steals,world_errors,(unsigned)world_batch};put(c,sizeof c);
    put(world_used,sizeof world_used);
    /* Dead state is left out: a silent sample voice's envelope and levels are
       never mixed and every start rewrites all of them; a sequencer transport
       with no stream and no sounding note gets volume, pan and ramps from its
       next start before any note. A request stopped in its own batch never
       started, so only these may keep older values. */
    Smsb seq=world_sequence;
    for(unsigned k=0;k<2;k++) {
        int sounding=seq.streams[k].active;
        for(unsigned v=0;v<SMSB_VOICES;v++)sounding|=seq.voices[v].active && seq.voices[v].owner==k;
        if(!sounding){seq.global_volume[k]=seq.global_pan[k]=0;memset(seq.volume_ramp+k,0,sizeof *seq.volume_ramp);memset(seq.pan_ramp+k,0,sizeof *seq.pan_ramp);}
    }
    what="sequence";put(&seq,sizeof seq);
    const OsbVoice *voices[2]={&world_voice,&world_common_voice};
    const SmsbEnvelope *envelopes[2]={&world_envelope,&world_common_envelope};
    const unsigned *levels[2]={&world_level,&world_common_level},*totals[2]={&world_total,&world_common_total};
    for(unsigned i=0;i<2;i++) {
        SmsbEnvelope e={0};unsigned l[2]={0,0};
        if(voices[i]->active){e=*envelopes[i];l[0]=*levels[i];l[1]=*totals[i];}
        what=i ? "common voice":"voice";put(voices[i],sizeof *voices[i]);
        what=i ? "common envelope/levels":"envelope/levels";put(&e,sizeof e);put(l,sizeof l);
    }
    what="audio_channels";put(&audio_channels,sizeof audio_channels);what="backends";put(audio_backends,sizeof audio_backends);
}
static void mix(unsigned buffers)
{
    short pcm[2048];
    for(unsigned b=0;b<buffers;b++) {
        audio_cb(pcm,1024,NULL);what="pcm";put(pcm,sizeof pcm);
        for(unsigned i=0;i<2048;i++)heard|=pcm[i]!=0;
        if(b&1)audio_world_tick();
    }
}
static void request(unsigned kind,unsigned i)
{
    float p[3]={(float)((i*37u)%200u)-100.f,(float)(i%7u),(float)((i*53u)%160u)-80.f};
    unsigned t=0;
    if(kind==0)t=audio_world_sound(-(int)crow,p); /* as a crow asks: reference -4 */
    else if(kind==1 && nseq)t=audio_world_sequence((int)seq_programs[i%nseq],p);
    else if(kind==2 && nosb)t=audio_world_sound((int)osb_programs[i%nosb],p);
    else if(kind==3)t=audio_world_common(5,p);
    what="token";put(&t,sizeof t);
    if(t && nheld<sizeof held/sizeof *held)held[nheld++]=t;
}
static void open_batch(void){if(batched)audio_world_batch(1);}
static void close_batch(void)
{
    if(!batched)return;
    int outer=world_batch==1;
    if(outer)for(unsigned i=0;i<WORLD_AUDIO_HANDLES;i++)deferred+=world_audio[i].pending!=0;
    audio_world_batch(0);
    if(!outer){assert(world_batch>0);return;} /* the inner close of a nested pair starts nothing */
    for(unsigned i=0;i<WORLD_AUDIO_HANDLES;i++)assert(!world_audio[i].pending);
}
/* kinds: bit 0 the crows' sequence, 1 other sequences, 2 samples, 3 the common voice. */
static void burst(unsigned seed,unsigned count,unsigned kinds,int stop_newest)
{
    unsigned options[4],n=0;
    for(unsigned k=0;k<4;k++)if(kinds&(1u<<k))options[n++]=k;
    open_batch();
    for(unsigned i=0;i<count;i++) {
        request(options[(seed+i)%n],seed+i);
        if(i==count/2){open_batch();close_batch();} /* a nested pair flushes nothing */
    }
    /* A request stopped in its own batch never starts, but leaves its channel as the immediate path does. */
    if(stop_newest && nheld){unsigned t=held[--nheld];audio_world_stop(t);put(&t,sizeof t);}
    close_batch();
}
/* The next frame of level_npc_sound: finished owners are stopped, the others follow their person. */
static void follow(unsigned frame)
{
    open_batch();unsigned keep=0;
    for(unsigned i=0;i<nheld;i++) {
        unsigned t=held[i];int finished=audio_world_finished(t);what="finished";put(&finished,sizeof finished);
        if(finished){audio_world_stop(t);continue;}
        float p[3]={(float)frame*3.f-40.f,2.f,(float)i-20.f};audio_world_position(t,p);held[keep++]=t;
    }
    nheld=keep;close_batch();
}
/* Requests stopped in their own batch: they never start, so the batch alone
   must mark what their starts would have marked for a mix in flight. */
static void stopped_in_batch(unsigned seed)
{
    open_batch();unsigned before=nheld;
    request(1,seed);request(2,seed+1);if(world_common)request(3,seed+2);
    while(nheld>before){unsigned t=held[--nheld];audio_world_stop(t);what="token";put(&t,sizeof t);}
    close_batch();
}
#if JGR_AUDIO_ME
static void in_flight(void)
{
    int kind=burst_in_flight;
    if(!kind)return;
    burst_in_flight=0;assert(audio_mix_pending);
    if(kind==1){burst(900,40,1u|2u|4u|8u,0);follow(90);}
    else stopped_in_batch(950); /* nothing else is playing: the touch decides the commit */
}
#endif
static void script(void)
{
    /* The crows of a street: one sequence each, all in one frame. Only the
       last owner of each transport is left playing, in both paths. */
    burst(0,63,1u,0);dump_state(1);
    unsigned live=0;for(unsigned i=0;i<WORLD_AUDIO_HANDLES;i++)live+=world_audio[i].token && !world_audio[i].finished;
    assert(live==2);
    mix(4);follow(1);dump_state(2);mix(4);
    for(unsigned round=0;round<6;round++) {
        burst(100+round*50,7+round*9,round&1 ? 1u|2u|4u|8u:4u|8u,round==3);dump_state(10+round);
        mix(3);follow(10+round);dump_state(20+round);mix(2);
    }
    burst(500,31,1u,0);mix(1);burst(600,24,1u|4u,1);dump_state(40);mix(6);
#if JGR_AUDIO_ME
    burst_in_flight=1;mix(1);assert(!burst_in_flight);dump_state(50);mix(4);
#endif
    for(unsigned i=0;i<nheld;i++)audio_world_stop(held[i]);
    nheld=0;dump_state(60);mix(4);
#if JGR_AUDIO_ME
    assert(smsb_is_idle(&world_sequence) && !world_voice.active && !world_common_voice.active);
    burst_in_flight=2;mix(1);assert(!burst_in_flight);dump_state(61);mix(4);
#endif
    stopped_in_batch(970);dump_state(62);mix(2);
    for(unsigned f=0;f<40;f++){burst(1000+f*13,3,1u|2u|4u|8u,0);mix(1);follow(100+f);}
    dump_state(70);mix(2);
    /* A program the bank allows whose data would fail to start: the batch
       refuses it as the immediate path does (token 0, one error), stealing
       the transport first. */
    const unsigned char *bank=world_sequence.sequence;unsigned size=world_sequence.sequence_size,bad=seq_programs[0],at;
    unsigned char *copy=malloc(size);assert(copy);memcpy(copy,bank,size);
    memcpy(&at,copy+16+bad*4,4);copy[at]^=0xff;world_sequence.sequence=copy;
    assert(smsb_check(&world_sequence,0,bad)==-3);
    unsigned errors=world_errors;
    open_batch();
    for(unsigned i=0;i<6;i++) {
        float p[3]={(float)i*9.f,0.f,-30.f};unsigned t=i&1 ? audio_world_sequence((int)bad,p):audio_world_sound((int)osb_programs[i%nosb],p);
        what="token";put(&t,sizeof t);if(i&1)assert(!t);
        if(t)held[nheld++]=t;
    }
    close_batch();assert(world_errors==errors+3);
    dump_state(80);mix(2);
    for(unsigned i=0;i<nheld;i++)audio_world_stop(held[i]);
    nheld=0;mix(2);world_sequence.sequence=bank;free(copy);
    dump_state(81);mix(2);
}
static size_t run(int mode,unsigned char **out)
{
    int fd[2];assert(!pipe(fd));fflush(stdout);
    pid_t child=fork();assert(child>=0);
    if(!child) {
        close(fd[0]);trace=fdopen(fd[1],"wb");assert(trace);batched=mode;debug=getenv("WORLD_BATCH_DEBUG")!=NULL;
        script();
        if(batched)assert(deferred>0);
        assert(heard);
        fclose(trace);_exit(0);
    }
    close(fd[1]);size_t size=0,cap=1u<<20;unsigned char *b=malloc(cap);assert(b);
    for(;;) {
        if(size==cap){cap*=2;b=realloc(b,cap);assert(b);}
        ssize_t n=read(fd[0],b+size,cap-size);assert(n>=0);
        if(!n)break;
        size+=(size_t)n;
    }
    close(fd[0]);int status=0;assert(waitpid(child,&status,0)==child);
    if(!WIFEXITED(status) || WEXITSTATUS(status)){fprintf(stderr,"stage %d mode %d: child failed (%d)\n",stage,mode,status);exit(1);}
    *out=b;return size;
}
int main(void)
{
#define LOAD(name) do{extern int source_data_##name##_load(void);assert(!source_data_##name##_load());}while(0)
    LOAD(audio_mix_tables);LOAD(audio_spatial_tables);LOAD(smsb_tables);LOAD(reverb_parameters);
    LOAD(player_sound_tables);LOAD(world_audio_tables);LOAD(enemy_audio_tables);
    LOAD(ptr_audio_channel_tables);LOAD(ptr_street_prop_audio);LOAD(ptr_event_audio_tables);
#undef LOAD
    audio_init(NULL);audio_reverb_enable(0);
    const int stages[]={1,2,3};unsigned compared=0;
    for(unsigned s=0;s<sizeof stages/sizeof *stages;s++) {
        stage=stages[s];assert(!audio_load_world(stage));
        const float listener[3]={0};audio_world_listener(listener,0x1234,atan_bam);
        nseq=nosb=0;crow=0;
        for(unsigned p=0;p<17;p++)if((world_sequence.allowed_programs&(1u<<p)) && !smsb_check(&world_sequence,0,p))seq_programs[nseq++]=p;
        for(unsigned p=0;p<world_part_count && nosb<64;p++)if(world_parts[p].program.samples)osb_programs[nosb++]=p;
        assert(nseq && nosb);
        crow=world_sequence.allowed_programs&(1u<<4) ? 4:seq_programs[0];
        unsigned char *a,*b;size_t na=run(0,&a),nb=run(1,&b);
        if(na!=nb || memcmp(a,b,na)) {
            size_t at=0;while(at<na && at<nb && a[at]==b[at])at++;
            fprintf(stderr,"stage %d: batched trace differs at byte %zu of %zu/%zu\n",stage,at,na,nb);return 1;
        }
        printf("stage %d: %zu trace bytes equal (crow program %u, %u sequences, %u samples%s)\n",
            stage,na,crow,nseq,nosb,world_common ? ", common voice":"");
        free(a);free(b);compared++;audio_free_world();
    }
    assert(audio_shutdown());
    printf("world sound batches match one request at a time in %u stages\n",compared);return 0;
}
