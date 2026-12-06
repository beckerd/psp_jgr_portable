/* Real callback, mixer and recovery code; only PSP dispatch/reset is faked.
   Faults may leave half an uncommitted DSP bank written before reset. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
static unsigned allocations;
static void *counted_memalign(size_t alignment,size_t size)
{allocations++;return memalign(alignment,size);}
#define memalign counted_memalign
#include "../src/audio.c"
static void record_cache(void *ptr,unsigned bytes);
#define sceKernelDcacheWritebackInvalidateRange record_cache
#define sceKernelDcacheInvalidateRange record_cache
#include "../src/audio_me.c"
#undef sceKernelDcacheWritebackInvalidateRange
#undef sceKernelDcacheInvalidateRange
#undef memalign
static int transport_online=1,resume_requested,allow_recover=1,allow_fence=1;
static int fault,active_fault,reply,full_submission;
static unsigned mix_submissions,reverb_submissions,recover_calls,fence_calls;
static AudioMixJob expected_job;
static ReverbStorage expected_storage;
static Smsb expected_sequences[AUDIO_JOB_SEQUENCES];
static int expected_wet[REVERB_JOB_FRAMES][2];
static unsigned expected_bank;
static unsigned sequence_cache_bytes;
static void (*in_flight)(void);
static void record_cache(void *ptr,unsigned bytes)
{if(ptr==mix_sequences)sequence_cache_bytes+=bytes;}
void me_init(void){transport_online=1;}
int me_available(void){return transport_online;}
#if JGR_RUNTIME_REPORTS
void me_boot_log(const char *event,int a,int b){(void)event;(void)a;(void)b;}
void me_boot_log_flush(void){}
#endif
int me_begin(int (*fn)(int),int arg)
{
    (void)arg;assert(transport_online);active_fault=0;
    if(fn==audio_mix_job_worker) {
        mix_submissions++;full_submission=1;active_fault=fault;fault=0;
        expected_storage=audio_reverb_storage;expected_job=*mix_job;
        expected_job.storage=&expected_storage;expected_job.output.sequences=expected_sequences;
        expected_bank=mix_job->bank^1;
        int expected=audio_mix_job_execute(&expected_job);
        assert(expected==(int)(0x4d49584au^mix_job->serial^mix_job->count));
        if(active_fault==1) {
            unsigned count=mix_job->count;mix_job->count/=2;
            audio_mix_job_execute(mix_job);mix_job->count=count;reply=0;
        } else {
            reply=audio_mix_job_execute(mix_job);
            if(active_fault==2)reply^=1;
        }
        if(in_flight)in_flight();
    } else {
        assert(fn==reverb_job_worker);reverb_submissions++;
        expected_storage=audio_reverb_storage;ReverbJob reference=job;
        reference.storage=&expected_storage;reference.wet=expected_wet;
        expected_bank=job.bank^1;
        assert(reverb_job_execute(&reference)==(int)(0x13579bdfu^job.serial^job.count));
        reply=reverb_job_execute(&job);
        assert(!memcmp(job.wet,expected_wet,job.count*sizeof *job.wet));
    }
    return 0;
}
int me_wait(unsigned timeout)
{assert(timeout==18000u || timeout==100000u);return active_fault!=1;}
int me_wait_paced(unsigned timeout,unsigned *expected){assert(expected);return me_wait(timeout);}
int me_result(void){return reply;}
int me_recover(void){recover_calls++;return allow_recover;}
int me_fence(void){fence_calls++;return allow_fence;}
int me_shutdown(void){return allow_fence;}
int me_resume_pending(void){return resume_requested;}
int me_service_resume(void){resume_requested=0;transport_online=1;return 1;}
void me_note_suspend(void){transport_online=0;}
void me_note_resume(void){resume_requested=1;}
void me_note_exit(void){transport_online=0;}
void me_profile_read(MeProfile *p){memset(p,0,sizeof *p);}
void stream_init(const char *p){(void)p;}
void stream_shutdown(void){}
unsigned stream_read_pcm(short (*out)[2],unsigned frames,unsigned *missing)
{(void)out;(void)frames;*missing=0;return 0;}
static void check_dsp(void)
{
    const PackedReverb *a=audio_reverb_storage.bank+bank,*b=expected_storage.bank+expected_bank;
    assert(!memcmp(a,b,offsetof(PackedReverb,started)+sizeof a->started));
}
static void callback(void)
{
    short out[2048];full_submission=0;audio_cb(out,1024,NULL);
    if(audio_me_quarantined()) {
        for(unsigned i=0;i<2048;i++)assert(out[i]==0);
        assert(audio_mix_pending && audio_memory_borrowed);return;
    }
    if(full_submission) {
        assert(!memcmp(out,expected_job.pcm,sizeof out));
        if(mix_job) {
            AudioJobState want=expected_job.output;want.sequences=mix_job->output.sequences;
            assert(!memcmp(&want,&mix_job->output,sizeof want));
            assert(!memcmp(mix_job->output.sequences,expected_sequences,want.sequence_count*sizeof(Smsb)));
            assert(!memcmp(&mix_job->music_decode,&expected_job.music_decode,sizeof mix_job->music_decode));
        }
    }
    if(audio_me_owns_state())check_dsp();
    assert(!audio_mix_pending && !audio_memory_borrowed);
}
static void wait_for_retry(int resized)
{
    unsigned before=mix_submissions,alloc=allocations,limit=mix_retry_frames/1024+2;
    Smsb *sequences=mix_sequences;unsigned cap=mix_sequence_capacity;
    assert(mix_retry_frames && !audio_me_full_mixer());
    while(mix_submissions==before && limit--)callback();
    assert(mix_submissions==before+1 && !mix_retry_frames && audio_me_full_mixer());
    assert(mix_sequence_capacity==cap+(unsigned)resized && allocations==alloc+(unsigned)resized);
    if(!resized)assert(mix_sequences==sequences);
    assert(mix_job->input.sequences==mix_sequences &&
           mix_job->output.sequences==mix_sequences+mix_job->input.sequence_count);
#if JGR_RUNTIME_REPORTS
    assert(audio_me_status()==AUDIO_ME_FULL);
#endif
}
static void prepare(void)
{
#define LOAD(name) do{extern int source_data_##name##_load(void);assert(!source_data_##name##_load());}while(0)
    LOAD(audio_mix_tables);LOAD(audio_spatial_tables);LOAD(smsb_tables);LOAD(reverb_parameters);
    LOAD(player_sound_tables);LOAD(world_audio_tables);LOAD(enemy_audio_tables);
    LOAD(ptr_audio_channel_tables);LOAD(ptr_street_prop_audio);LOAD(ptr_event_audio_tables);
#undef LOAD
    audio_init(NULL);
    assert(profile.verify_status==1);
    assert(!audio_load_world(1));const float origin[3]={0};assert(audio_world_sound(-7,origin));
}
static void fade_while_idle(void)
{
    assert(audio_mix_pending && mix_job->input.sequence_count==1 &&
           mix_job->input.sequences[0].sequence==menu_sequence.sequence);
    audio_smsb_pan(&world_sequence,0,-63);
    audio_smsb_volume(&world_sequence,1,12);
    assert(!audio_smsb_fade_pan(&world_sequence,0,80,64));
    assert(!audio_smsb_fade_volume(&world_sequence,1,93,80));
}
static void start_while_idle(void)
{
    assert(audio_mix_pending && !mix_job->input.sequence_count);
    assert(!audio_smsb_start(&world_sequence,1,7));
}
static void release_during_mix(void)
{assert(audio_mix_pending);audio_smsb_release(&world_sequence,1);}
static void rebind_while_idle(void)
{
    assert(audio_mix_pending && !mix_job->input.sequence_count);
    const unsigned char *old=world_sequence.sequence;
    audio_free_world();assert(!audio_load_world(1) && world_sequence.sequence!=old);
}
static void idle_transactions(void)
{
    assert(!audio_load_menu());
    smsb_release(&world_sequence,0);smsb_release(&world_sequence,1);
    world_sequence.sample_clock=43;world_sequence.skips=440;world_sequence.divider=3;
    world_sequence.irq=~0u;world_sequence.streams[1].clock=~0u-25;
    assert(!audio_menu_sound(0));
    Smsb want=world_sequence;
    short out[2048];int reference[1024][3];
    smsb_next_buffer(&want,reference,1024);
    assert(!smsb_fade_pan(&want,0,80,64) && !smsb_fade_volume(&want,1,93,80));
    sequence_cache_bytes=0;in_flight=fade_while_idle;callback();in_flight=NULL;
    assert(!memcmp(&world_sequence,&want,sizeof want));
    unsigned one=(2*sizeof(Smsb)+63u)&~63u;
    assert(sequence_cache_bytes==2*one && mix_sequence_capacity==2);

    smsb_release(&menu_sequence,0);
    want=world_sequence;assert(!smsb_start(&want,1,7));
    sequence_cache_bytes=0;in_flight=start_while_idle;callback();in_flight=NULL;
    assert(!memcmp(&world_sequence,&want,sizeof want) && sequence_cache_bytes==0);
    smsb_release(&want,1);
    in_flight=release_during_mix;callback();in_flight=NULL;
    assert(!memcmp(&world_sequence,&want,sizeof want));

    in_flight=rebind_while_idle;callback();in_flight=NULL;
    assert(world_sequence.irq==0 && world_sequence.sample_clock==0);
    /* A recovered timeout mixes the original buffer on the CPU. Commit
       the omitted bank exactly once. An unfenced job commits nothing. */
    want=world_sequence;smsb_next_buffer(&want,reference,1024);
    fault=1;sequence_cache_bytes=0;callback();
    assert(profile.mix_recoveries==1 && !memcmp(&want,&world_sequence,sizeof want));
    assert(sequence_cache_bytes==0);
    audio_me_retry_mix(44100);
    allow_recover=allow_fence=0;fault=1;audio_cb(out,1024,NULL);
    assert(audio_me_quarantined() && !memcmp(&want,&world_sequence,sizeof want));
    assert(audio_mix_pending && audio_memory_borrowed);
    allow_fence=1;audio_free_menu();
}
int main(int argc,char **argv)
{
    assert(argc==2);const char *test=argv[1];
    if(!strcmp(test,"startup"))fault=1;
    prepare();
    if(!strcmp(test,"idle")) {
        idle_transactions();
    } else if(!strcmp(test,"startup")) {
        assert(profile.mix_verify_status!=1 && !mix_retry_frames && !audio_me_full_mixer());
        unsigned before=mix_submissions;for(unsigned i=0;i<100;i++)callback();
        assert(mix_submissions==before && !profile.mix_retry_attempts);
    } else {
        assert(profile.mix_verify_status==1 && audio_me_full_mixer());callback();
        if(!strcmp(test,"quarantine")){allow_recover=allow_fence=0;}
        if(!strcmp(test,"fence_cpu"))allow_recover=0;
        fault=!strcmp(test,"bad_reply") ? 2:1;callback();
        if(!strcmp(test,"quarantine")) {
            assert(audio_me_quarantined() && !mix_retry_frames);
            AudioMixJob before=*mix_job;unsigned submitted=mix_submissions;
            audio_me_retry_mix(1000000);assert(!memcmp(&before,mix_job,sizeof before) && mix_submissions==submitted);
            audio_me_release_idle_mix();assert(mix_job && mix_sequences);
            assert(!audio_shutdown() && mix_job);allow_fence=1;
        } else if(!strcmp(test,"fence_cpu")) {
            assert(!audio_me_owns_state() && !mix_job && !mix_retry_frames);
        } else if(!strcmp(test,"bad_reply")) {
            assert(profile.mix_fail_kind==3 && !mix_retry_frames && !audio_me_full_mixer());
            unsigned before=mix_submissions;for(unsigned i=0;i<100;i++)callback();
            assert(mix_submissions==before && !mix_sequences && !profile.mix_retry_attempts);
        } else {
            assert(profile.mix_fail_kind==2 && profile.mix_runtime_timeouts==1 && mix_retry_frames==44100);
#if JGR_RUNTIME_REPORTS
            assert(audio_me_status()==AUDIO_ME_RETRY);
#endif
            if(!strcmp(test,"suspend")) {
                unsigned remaining=mix_retry_frames;
                callback();remaining=mix_retry_frames;transport_online=0;resume_requested=1;
                audio_me_retry_mix(1000000);assert(mix_retry_frames==remaining);
                audio_me_service_resume();assert(mode==1 && !resume_requested);
            } else if(!strcmp(test,"exit")) {
                unsigned remaining=mix_retry_frames;transport_online=0;
                audio_me_retry_mix(1000000);assert(mix_retry_frames==remaining && !profile.mix_retry_attempts);
                transport_online=1;
            }
            if(!strcmp(test,"dry"))audio_reverb_enable(0);
            if(!strcmp(test,"resize"))menu_sequence=world_sequence;
            wait_for_retry(!strcmp(test,"resize"));assert(profile.mix_retry_successes==1);
            if(!strcmp(test,"retry")) {
                const unsigned delays[]={88200,176400,352800,352800};
                for(unsigned i=0;i<4;i++) {
                    fault=1;callback();assert(mix_retry_frames==delays[i]);wait_for_retry(0);
                }
                assert(profile.mix_runtime_timeouts==5 && profile.mix_retry_attempts==5 && profile.mix_retry_successes==5);
                for(unsigned i=0;i<87;i++)callback();assert(!mix_retry_shift);
                fault=1;callback();assert(mix_retry_frames==44100);wait_for_retry(0);
#if JGR_RUNTIME_REPORTS
                /* Reading interval statistics must not reset recovery history. */
                AudioMeProfile a,b;audio_me_profile_read(&a);audio_me_profile_read(&b);
                assert(a.mix_retry_attempts==6 && a.mix_retry_successes==6 && b.mix_retry_successes==6);
#endif
            }
        }
    }
    audio_free_world();assert(audio_shutdown());assert(!mix_job && !mix_sequences && !mix_retry_frames);
    printf("audio retry %s passed: real PCM, sequencer state, DSP bank, reset/fence, workspace and retry policy\n",test);
}
