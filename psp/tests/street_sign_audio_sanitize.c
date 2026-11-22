/* Real bank17/program7 through production audio and the real mixer worker.
   Host transport checks routing/lifetime, not PSP hardware speed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int forbid_io;
static FILE *checked_open(const char *p,const char *m){assert(!forbid_io);return fopen(p,m);}
static size_t checked_read(void *p,size_t n,size_t c,FILE *f){assert(!forbid_io);return fread(p,n,c,f);}
static void *checked_malloc(size_t n){assert(!forbid_io);return malloc(n);}
static void *checked_calloc(size_t n,size_t c){assert(!forbid_io);return calloc(n,c);}
#define fopen checked_open
#define fread checked_read
#define malloc checked_malloc
#define calloc checked_calloc
#include "../src/audio.c"
#undef fopen
#undef fread
#undef malloc
#undef calloc
#if JGR_AUDIO_ME
static void inspect_job(void);
#define AUDIO_ME_TEST_HOOK inspect_job
#include "audio_me_transport_test.inc"
static unsigned resident_jobs,idle_jobs;
static void inspect_job(void){
    unsigned world_jobs=0;
    for(unsigned i=0;i<mix_job->input.sequence_count;i++){
        const Smsb *s=mix_job->input.sequences+i;
        assert(!smsb_is_idle(s));
        if(s->sequence==world_sequence.sequence){
            assert(s->patch==world_sequence.patch);world_jobs++;
        }
    }
    assert(world_jobs==!smsb_is_idle(&world_sequence));
    if(world_jobs)resident_jobs++;else idle_jobs++;
}
#endif
void stream_init(const char *p){(void)p;}
void stream_shutdown(void){}
unsigned stream_read_pcm(short (*out)[2],unsigned frames,unsigned *missing)
{(void)out;(void)frames;*missing=0;return 0;}
int main(void){
#define LOAD(name) do{extern int source_data_##name##_load(void);assert(!source_data_##name##_load());}while(0)
    LOAD(audio_mix_tables);LOAD(audio_spatial_tables);LOAD(smsb_tables);LOAD(reverb_parameters);
    LOAD(player_sound_tables);LOAD(world_audio_tables);LOAD(enemy_audio_tables);
    LOAD(ptr_audio_channel_tables);LOAD(ptr_street_prop_audio);LOAD(ptr_event_audio_tables);
#undef LOAD
    audio_init(NULL);audio_reverb_enable(0);assert(!audio_load_world(1));
    assert(world_sequence.allowed_programs&(1u<<7));
    const float origin[3]={0};unsigned errors=world_sequence.errors;
    forbid_io=1;
    for(unsigned cycle=0;cycle<4;cycle++){
        unsigned h=audio_world_sound(-7,origin);assert(h && !audio_world_finished(h));
        WorldAudioHandle *owner=world_find(h);assert(owner && owner->bank==17 && owner->program==7);
        int heard=0;short pcm[2048];
        for(unsigned frame=0;frame<480;frame++){
            audio_cb(pcm,1024,NULL);audio_world_tick();
            for(unsigned i=0;i<2048;i++)heard|=pcm[i]!=0;
        }
        assert(heard && audio_world_finished(h));audio_world_stop(h);
    }
    unsigned h=audio_world_sound(-7,origin);assert(h);audio_world_suspend(1);
    assert(audio_world_finished(h) && !audio_world_sound(-7,origin));
    audio_world_stop(h);audio_world_suspend(0);
    h=audio_world_sound(-7,origin);assert(h);audio_world_stop(h);
    assert(world_sequence.errors==errors && !world_errors);
#if JGR_AUDIO_ME
    assert(audio_me_full_mixer() && resident_jobs && idle_jobs &&
           resident_jobs+idle_jobs==transport_jobs && transport_jobs>1000);
#endif
    forbid_io=0;audio_free_world();assert(audio_shutdown());
    puts("sign sound: cached playback, ME routing, lifetime and suspend passed");return 0;
}
