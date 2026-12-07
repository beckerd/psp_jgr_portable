/* Exercise production preload, cache, mixer and deferred retirement using
   the locally generated enemy bank. Only PSP transport and file/heap faults
   are stubbed; no game data is embedded in this test. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned opens;
static int forbid_files,reject_bank;
static size_t allocation_limit;
static FILE *test_fopen(const char *path,const char *mode)
{
    assert(!forbid_files);opens++;
    if(reject_bank && strstr(path,"enemyaudio.bin"))return NULL;
    return fopen(path,mode);
}
static void *test_malloc(size_t n)
{return allocation_limit && n>allocation_limit ? NULL:malloc(n);}
#define fopen test_fopen
#define malloc test_malloc
#include "../src/audio.c"
#undef fopen
#undef malloc
#if JGR_AUDIO_ME
static void during_job(void);
#define AUDIO_ME_TEST_HOOK during_job
#include "audio_me_transport_test.inc"
#endif
void stream_init(const char *p){(void)p;}
void stream_shutdown(void){}
unsigned stream_read_pcm(short (*out)[2],unsigned frames,unsigned *missing)
{(void)out;(void)frames;*missing=0;return 0;}
static const float origin[3]={0};
static unsigned cue(unsigned ref)
{
    unsigned i=0;while(i<ENEMY_AUDIO_CUE_COUNT && ENEMY_AUDIO_CUES[i].reference!=ref)i++;
    assert(i<ENEMY_AUDIO_CUE_COUNT);return i;
}
static void stop_voices(void)
{
    for(unsigned i=0;i<ENEMY_AUDIO_HANDLES;i++)audio_channel_release(enemy_audio_handles+i);
    smsb_stop(&enemy_sequence,0);
}
static void play(unsigned ref)
{
    short out[2048];assert(!audio_enemy_sound((int)ref,origin));
    audio_cb(out,1024,NULL);int heard=0;for(unsigned i=0;i<2048;i++)heard|=out[i]!=0;
    assert(heard);stop_voices();
}
static void test_onishima(void)
{
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<17));
    AudioEnemyPreloadInfo p;audio_enemy_preload_info(&p);
    assert(p.planned_cues==8 && !p.missing_cues && !p.failures);
    assert(p.pinned_samples==2 && p.pinned_bytes==19224 && p.warm_samples==5);
    /* What the plan warmed stays beside the pins, though it is more than the
       cache's own 64 KiB. */
    static const unsigned warmed[5]={0x110000,0x110001,0x110002,0x110003,0x110004};
    unsigned warm_bytes=0;
    for(unsigned i=0;i<5;i++){assert(enemy_audio_samples[cue(warmed[i])]);warm_bytes+=enemy_audio_samples[cue(warmed[i])]->bytes;}
    assert(warm_bytes>ENEMY_AUDIO_CACHE && enemy_audio_warm_bytes==warm_bytes);
    assert(p.sequence_bytes==228992 && enemy_audio_bytes==19224+warm_bytes);
    for(unsigned i=0;i<ENEMY_AUDIO_HANDLES;i++)assert(!enemy_audio_handles[i].voice.active);
    assert(!enemy_sequence.sequence); /* Preloading itself is silent. */
    unsigned before=opens;forbid_files=1;
    assert(!audio_preload_enemy_attacks(UINT64_C(1)<<17));
    for(unsigned cycle=0;cycle<3;cycle++){
        play(0x110002);play(0x110005);play(0x110005);play(0x110006);
        play(0x110003);play(0x110004);play(0xffff0011u);
        play(0x110000);play(0x110001);
    }
    forbid_files=0;assert(opens==before);
    /* A cue outside the plan is read when it is first wanted and shares the
       cache's own 64 KiB with the others of its kind: none of the plan's
       goes for it, and it is not read a second time. */
    play(0xa0000);assert(opens==before+1 && enemy_audio_samples[cue(0xa0000)]);
    for(unsigned i=0;i<5;i++)assert(enemy_audio_samples[cue(warmed[i])]);
    assert(enemy_audio_bytes<=ENEMY_AUDIO_BOUND);
    forbid_files=1;play(0xa0000);for(unsigned i=0;i<5;i++)play(warmed[i]);forbid_files=0;
    while(enemy_audio_evict(ENEMY_AUDIO_CUE_COUNT));
    assert(enemy_audio_bytes==19224 && enemy_audio_samples[cue(0x110005)] && enemy_audio_samples[cue(0x110006)]);
    forbid_files=1;play(0x110005);play(0x110006);forbid_files=0;
}
static void test_selection_and_budget(void)
{
    audio_free_enemies();unsigned before=opens;
    assert(!audio_preload_enemy_attacks(UINT64_C(1)<<44) && opens==before);
    assert(!enemy_audio_bytes && !enemy_sequence_image);
    assert(!audio_preload_enemy_attacks(UINT64_C(1)<<25));
    assert(enemy_audio_samples[cue(0x90001)] && !enemy_sequence_image && !enemy_audio_pin_bytes);
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<24));
    assert(enemy_audio_pinned[cue(0x80004)] && enemy_sequence_image);
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<30));
    assert(enemy_audio_pin_bytes==45479 && !enemy_sequence_image);
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<32));
    assert(enemy_audio_pinned[cue(0xf0003)] && !enemy_audio_samples[cue(0xd0003)]);
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<27));
    assert(enemy_audio_samples[cue(0x10006)] && enemy_audio_samples[cue(0x10007)]);
    assert(enemy_audio_pinned[cue(0x1000d)] && !enemy_sequence_image);
    /* The riot squads that come without the formation shout it as well. */
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<4));
    assert(enemy_audio_pinned[cue(0x1000c)] && enemy_audio_samples[cue(0x1000d)] && !enemy_audio_pinned[cue(0x1000d)]);
    /* The police and Onishima together, as Shibuya has them: the police's
       two shouts are warmed first and are still there after his five lines. */
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<17|UINT64_C(1)));
    assert(enemy_audio_samples[cue(4)] && enemy_audio_samples[cue(13)] && enemy_audio_samples[cue(0x110004)]);
    assert(enemy_audio_bytes==enemy_audio_pin_bytes+enemy_audio_warm_bytes);
    {unsigned before_play=opens;forbid_files=1;play(4);play(13);play(0x110001);play(0x110004);forbid_files=0;assert(opens==before_play);}
    audio_free_enemies();assert(audio_preload_enemy_attacks(UINT64_MAX)<0);
    AudioEnemyPreloadInfo p;audio_enemy_preload_info(&p);
    assert(p.pinned_bytes<=128*1024 && enemy_audio_warm_bytes<=ENEMY_AUDIO_WARM_LIMIT);
    assert(enemy_audio_bytes-p.pinned_bytes<=ENEMY_AUDIO_CACHE+enemy_audio_warm_bytes);
    assert(p.failures && p.missing_cues && p.sequence_bytes==228992);
    assert(enemy_audio_pinned[cue(0x110005)] && enemy_audio_pinned[cue(0x110006)]);
    forbid_files=1;play(0x110005);play(0x110006);forbid_files=0;
}
static void test_optional_failures(void)
{
    audio_free_enemies();reject_bank=1;assert(audio_preload_enemy_attacks(UINT64_C(1)<<17)<0);
    AudioEnemyPreloadInfo p;audio_enemy_preload_info(&p);
    assert(p.failures==8 && p.missing_cues==8 && !p.pinned_bytes && !p.sequence_bytes && !enemy_audio_warm_bytes);
    reject_bank=0;play(0x110005); /* Failed warmup preserves ordinary playback. */
    audio_free_enemies();allocation_limit=9500;
    assert(audio_preload_enemy_attacks(UINT64_C(1)<<17)<0);
    audio_enemy_preload_info(&p);
    assert(p.pinned_samples==1 && p.pinned_bytes==1897 && p.missing_cues==7);
    allocation_limit=0;play(0x110005);assert(enemy_audio_pinned[cue(0x110006)]);
    /* A real request can reclaim idle pins under allocation pressure, while
       a currently playing resident must never be evicted. */
    assert(!audio_preload_enemy_attacks(UINT64_C(1)<<17));
    assert(!audio_enemy_sound(0x110005,origin));allocation_limit=9500;
    assert(audio_enemy_sound(0xa0000,origin)<0);
    assert(enemy_audio_samples[cue(0x110005)] && enemy_audio_pinned[cue(0x110005)]);
    assert(!enemy_audio_samples[cue(0x110006)] && !enemy_audio_pinned[cue(0x110006)]);
    allocation_limit=0;stop_voices();play(0xa0000);
}
static int forward_angle(float x,float z){(void)x;(void)z;return 0;}
static void test_following_actor_voice(void)
{
    const float distant[3]={2000.f,0.f,0.f};
    enum {launch=0xd0001,gun=0xd0000};
    audio_free_enemies();
    audio_world_listener(origin,0,forward_angle);

    /* Starts are deferred to held_tick. A same-tick follow must keep the
       request, but a follow next tick must never play a launch missed at range. */
    unsigned owner=audio_enemy_voice_offer(0,launch,distant);
    assert(owner && audio_enemy_voice_offer(owner,-1,distant)==owner);
    audio_enemy_held_tick(0);
    assert(!audio_enemy_voice_offer(owner,-1,origin));
    audio_enemy_held_tick(0);
    assert(!enemy_audio_samples[cue(launch)]);

    /* Missing wave data must also release its actor. A later gun entry
       can take the channel without retrying the old launch. */
    reject_bank=1;
    owner=audio_enemy_voice_offer(0,launch,origin);
    audio_enemy_held_tick(0);
    reject_bank=0;
    unsigned next=audio_enemy_voice_offer(owner,gun,origin);
    assert(next && next!=owner);
    audio_enemy_held_tick(0);
    assert(enemy_audio_samples[cue(gun)] && !enemy_audio_samples[cue(launch)]);
    assert(audio_enemy_voice_offer(next,-1,origin)==next);
    audio_enemy_held_tick(1);
}
#if JGR_AUDIO_ME
static int retire_during_job,retirement_checks;
static void during_job(void)
{
    if(!retire_during_job)return;retire_during_job=0;
    unsigned char pcm[4096];memcpy(pcm,mix_job->pcm,sizeof pcm);
    assert(mix_job->input.osb_count && mix_job->input.sequence_count);
    audio_free_enemies();assert(audio_retired && audio_memory_borrowed);
    /* The real worker re-reads its old samples after the main thread frees
       the level. ASan also catches premature reuse of the old sequence. */
    assert(audio_mix_job_execute(mix_job)==transport_reply);
    assert(!memcmp(pcm,mix_job->pcm,sizeof pcm));
    assert(!audio_preload_enemy_attacks(UINT64_C(1)<<17));
    assert(!audio_enemy_sound(0x110005,origin));
    assert(audio_mix_job_execute(mix_job)==transport_reply);
    assert(!memcmp(pcm,mix_job->pcm,sizeof pcm));retirement_checks++;
}
static void test_inflight_retirement(void)
{
    audio_free_enemies();assert(!audio_preload_enemy_attacks(UINT64_C(1)<<17));
    assert(!audio_enemy_sound(0x110005,origin));assert(!audio_enemy_sound((int)0xffff0011u,origin));
    short out[2048];retire_during_job=1;audio_cb(out,1024,NULL);
    assert(retirement_checks==1 && !audio_retired && !audio_memory_borrowed && !audio_mix_pending);
    unsigned live=0;for(unsigned i=0;i<ENEMY_AUDIO_HANDLES;i++)if(enemy_audio_handles[i].voice.active){
        assert(enemy_audio_handles[i].cue->reference==0x110005 && !enemy_audio_handles[i].voice.position);live++;
    }
    assert(live==1 && !enemy_sequence.sequence);
    forbid_files=1;audio_cb(out,1024,NULL);play(0xffff0011u);forbid_files=0;
}
#endif
int main(void)
{
    /* The prepared bank and validated tables are explicitly supplied by the
       test runner. Never compile the original table values into the harness. */
#define LOAD_TABLE(name) do{extern int source_data_##name##_load(void);assert(!source_data_##name##_load());}while(0)
    LOAD_TABLE(audio_mix_tables);LOAD_TABLE(audio_spatial_tables);LOAD_TABLE(smsb_tables);
    LOAD_TABLE(reverb_parameters);LOAD_TABLE(player_sound_tables);LOAD_TABLE(world_audio_tables);
    LOAD_TABLE(enemy_audio_tables);LOAD_TABLE(ptr_audio_channel_tables);
    LOAD_TABLE(ptr_street_prop_audio);LOAD_TABLE(ptr_event_audio_tables);
#undef LOAD_TABLE
    audio_init(NULL);audio_reverb_enable(0);
    test_onishima();test_selection_and_budget();test_optional_failures();test_following_actor_voice();
#if JGR_AUDIO_ME
    test_inflight_retirement();assert(audio_me_full_mixer() && transport_jobs>20);
#endif
    audio_free_enemies();AudioEnemyPreloadInfo p;audio_enemy_preload_info(&p);
    assert(!p.pinned_bytes && !p.pinned_samples && !p.sequence_bytes && !p.planned_cues);
    assert(!enemy_audio_warm_bytes);
    assert(audio_shutdown());puts("enemy preload: selection, bounded cache, no-I/O playback, failures and retirement passed");return 0;
}
