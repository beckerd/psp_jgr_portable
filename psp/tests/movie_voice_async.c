/* The movie voice reader on real host threads, with synthetic ADX files and
   no game assets: the game thread never opens or reads a requested voice,
   a cancelled or replaced read publishes nothing and keeps nothing, a failed
   read is reported, a read interrupted by a suspend is made again, and
   shutdown waits for a read in flight. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define TEST_AUDIO_READER_NAME "movie_voice"
#include "message_async_psp.h"
static pthread_mutex_t gate_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_condition=PTHREAD_COND_INITIALIZER;
static int gate_reference=-1,gate_used,gate_entered,gate_release;
static atomic_uint file_opens,file_closes,slice_reads,game_thread_opens;
static atomic_int fail_read=-1,fail_open=-1,fail_next_read=-1;
static atomic_uint heap_limit;
static _Thread_local int reading_reference=-1;
static FILE *voice_fopen(const char *name,const char *mode)
{
    int reference;
    if(sscanf(name,"movievoice%d.adx",&reference)==1){
        /* Whoever reads, never under the scene lock. */
        assert(!test_scene_held);reading_reference=reference;
        if(!test_radio_thread)atomic_fetch_add(&game_thread_opens,1);
        if(atomic_load(&fail_open)==reference)return NULL;
        atomic_fetch_add(&file_opens,1);
    }
    return fopen(name,mode);
}
static size_t voice_fread(void *p,size_t size,size_t count,FILE *f)
{
    if(reading_reference>=0){
        assert(!test_scene_held);
        atomic_fetch_add(&slice_reads,1);
        pthread_mutex_lock(&gate_lock);
        if(reading_reference==gate_reference && !gate_used){
            gate_used=gate_entered=1;pthread_cond_broadcast(&gate_condition);
            while(!gate_release)pthread_cond_wait(&gate_condition,&gate_lock);
        }
        pthread_mutex_unlock(&gate_lock);
        if(atomic_load(&fail_read)==reading_reference)return 0;
        int once=reading_reference;
        if(atomic_compare_exchange_strong(&fail_next_read,&once,-1))return 0;
    }
    return fread(p,size,count,f);
}
static int voice_fclose(FILE *f)
{if(reading_reference>=0){atomic_fetch_add(&file_closes,1);reading_reference=-1;}return fclose(f);}
static void *voice_malloc(size_t size)
{unsigned limit=atomic_load(&heap_limit);return limit && size>limit ? NULL:malloc(size);}
#define fopen voice_fopen
#define fread voice_fread
#define fclose voice_fclose
#define malloc voice_malloc
#include "../src/audio.c"
#undef fopen
#undef fread
#undef fclose
#undef malloc
#if JGR_AUDIO_ME
static void during_job(void){}
#define AUDIO_ME_TEST_HOOK during_job
#include "audio_me_transport_test.inc"
#endif
void stream_init(const char *p){(void)p;}
void stream_shutdown(void){}
unsigned stream_read_pcm(short (*out)[2],unsigned frames,unsigned *missing)
{(void)out;(void)frames;*missing=0;return 0;}
static void put_be32(unsigned char *p,unsigned v)
{p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static void fixture(unsigned reference,unsigned blocks,int malformed)
{
    char name[40];snprintf(name,sizeof name,"movievoice%03u.adx",reference);FILE *f=fopen(name,"wb");assert(f);
    unsigned char h[36]={0x80,0,0,32,3,18,4,1,0,0,0xac,0x44,0,0,0,0,1,0xf4,3,0};
    put_be32(h+12,malformed ? 0xffffff:blocks*32);assert(fwrite(h,1,36,f)==36);
    unsigned char block[18]={0};block[1]=1;for(unsigned i=2;i<18;i++)block[i]=(unsigned char)(0x11+reference);
    for(unsigned i=0;i<blocks;i++)assert(fwrite(block,18,1,f)==1);assert(!fclose(f));
}
static void gate(int reference)
{pthread_mutex_lock(&gate_lock);gate_reference=reference;gate_used=gate_entered=gate_release=0;pthread_mutex_unlock(&gate_lock);}
static void release_gate(void)
{pthread_mutex_lock(&gate_lock);gate_release=1;pthread_cond_broadcast(&gate_condition);pthread_mutex_unlock(&gate_lock);}
static void wait_gate(void)
{
    for(unsigned i=0;i<5000;i++){
        pthread_mutex_lock(&gate_lock);int entered=gate_entered;pthread_mutex_unlock(&gate_lock);
        if(entered)return;sceKernelDelayThread(1000);
    }assert(!"reader did not reach the read gate");
}
static void wait_ready(void)
{
    for(unsigned i=0;i<5000;i++){
        assert(!audio_movie_voice_failed());if(audio_movie_voice_ready())return;sceKernelDelayThread(1000);
    }assert(!"reader did not publish the requested voice");
}
static void wait_failed(int expected)
{
    for(unsigned i=0;i<5000;i++){
        assert(!audio_movie_voice_ready());
        if(audio_movie_voice_failed()){lock_scene();int error=movie_voice_failure;unlock_scene();assert(error==expected);return;}
        sceKernelDelayThread(1000);
    }assert(!"reader did not report the failure");
}
static void wait_idle(void)
{
    for(unsigned i=0;i<5000;i++){
        lock_scene();int reading=movie_voice_reading;unlock_scene();
        if(!reading && atomic_load(&file_opens)==atomic_load(&file_closes))return;sceKernelDelayThread(1000);
    }assert(!"cancelled reader kept its file");
}
static void assert_none(void)
{lock_scene();assert(!movie_voice.active && !movie_voice.ready && !movie_voice_image && !movie_voice_failure && !movie_voice_start);unlock_scene();}
static unsigned samples(void)
{lock_scene();unsigned n=movie_voice.samples;unlock_scene();return n;}
static void playing(unsigned *position,int *active)
{int error;audio_movie_voice_info(position,active,&error);assert(!error);}

static void test_no_reader(void)
{
    /* Without a thread the read is made by the caller, as it always was. */
    test_thread_failure=1;unsigned before=atomic_load(&game_thread_opens);
    assert(!audio_request_movie_voice(1));assert(audio_movie_voice_ready() && !audio_movie_voice_failed());
    assert(atomic_load(&game_thread_opens)==before+1 && !test_thread_created);
    audio_free_movie_voice();assert_none();test_thread_failure=0;
}
static void test_request_then_start(void)
{
    /* A segment's voice: asked for, polled, started at the cut. The game
       goes on while the file is read. */
    unsigned game=atomic_load(&game_thread_opens),slices=atomic_load(&slice_reads),at;int active;
    short out[2048];
    gate(0);assert(!audio_request_movie_voice(0));wait_gate();
    assert(!audio_movie_voice_ready() && !audio_movie_voice_failed());
    audio_cb(out,1024,NULL);playing(&at,&active);assert(!at && !active);
    release_gate();wait_ready();
    assert(atomic_load(&game_thread_opens)==game);
    /* The poll of a movie tick joins the finished reader. */
    assert(!audio_movie_voice_failed() && !test_thread_created);
    /* 36 + 8192 blocks of 18 bytes: three slices. */
    assert(atomic_load(&slice_reads)==slices+3 && samples()==8192*32);
    playing(&at,&active);assert(!at && !active);
    audio_start_movie_voice();audio_cb(out,1024,NULL);playing(&at,&active);assert(at==1024 && active);
    /* What plays is the file, sample for sample. */
    FILE *f=fopen("movievoice000.adx","rb");assert(f);unsigned n=36+8192*18;
    unsigned char *data=malloc(n);assert(data && fread(data,1,n,f)==n);fclose(f);
    MovieVoice expected;assert(movie_voice_bind(&expected,data,n));expected.active=1;
    for(unsigned i=0;i<1024;i++)movie_voice_next(&expected);
    lock_scene();for(unsigned i=0;i<4096;i++)assert(movie_voice_next(&movie_voice)==movie_voice_next(&expected));unlock_scene();
    free(data);
    /* The next request ends the playing voice at once, as the load did. */
    gate(1);assert(!audio_request_movie_voice(1));
    playing(&at,&active);assert(!at && !active && !audio_movie_voice_ready());
    wait_gate();release_gate();wait_ready();assert(samples()==128*32);
    audio_free_movie_voice();wait_idle();assert_none();
}
static void test_request_with_start(void)
{
    /* A scripted line is asked for and started in the same tick: it starts
       when its read is published, without another call. */
    unsigned at;int active;short out[2048];
    gate(1);assert(!audio_request_movie_voice(1));audio_start_movie_voice();wait_gate();
    playing(&at,&active);assert(!active && !audio_movie_voice_ready());
    release_gate();wait_ready();playing(&at,&active);assert(active && !at);
    audio_cb(out,1024,NULL);playing(&at,&active);assert(at==1024);
    /* A start asked for a read that is then cancelled starts nothing later. */
    gate(0);assert(!audio_request_movie_voice(0));wait_gate();audio_start_movie_voice();
    audio_free_movie_voice();audio_start_movie_voice();assert_none();
    release_gate();wait_idle();assert_none();
    assert(!audio_request_movie_voice(1));wait_ready();playing(&at,&active);assert(!active);
    audio_free_movie_voice();wait_idle();assert_none();
}
static void test_cancel_and_replace(void)
{
    /* Freed in the middle of the read: nothing appears afterwards. */
    unsigned slices=atomic_load(&slice_reads);
    gate(0);assert(!audio_request_movie_voice(0));wait_gate();
    audio_free_movie_voice();assert_none();release_gate();wait_idle();assert_none();
    /* The cancelled read stopped at its next slice; the next free joins it. */
    assert(atomic_load(&slice_reads)==slices+1 && test_thread_created);
    audio_free_movie_voice();assert(!test_thread_created);
    /* Replaced before the reader has run a slice or after it has finished:
       only the last request is published. */
    for(unsigned round=0;round<20;round++){
        assert(!audio_request_movie_voice(0));
        if(round&1)sceKernelDelayThread(300*round);
        assert(!audio_request_movie_voice(1));wait_ready();assert(samples()==128*32);
    }
    audio_free_movie_voice();wait_idle();assert_none();
}
static void test_failures(void)
{
    atomic_store(&fail_open,0);assert(!audio_request_movie_voice(0));wait_failed(-2);atomic_store(&fail_open,-1);
    audio_free_movie_voice();assert_none();
    atomic_store(&fail_read,0);assert(!audio_request_movie_voice(0));wait_failed(-3);atomic_store(&fail_read,-1);
    assert(!audio_request_movie_voice(2));wait_failed(-3); /* a header that promises more than the file holds */
    atomic_store(&heap_limit,4096);assert(!audio_request_movie_voice(0));wait_failed(-3);atomic_store(&heap_limit,0);
    /* Outside the table nothing is asked and the failure in hand stays. */
    assert(audio_request_movie_voice(184)==-1 && audio_request_movie_voice(-1)==-1 && audio_movie_voice_failed());
    /* A failure does not outlive its request. */
    assert(!audio_request_movie_voice(1));wait_ready();audio_free_movie_voice();wait_idle();assert_none();
}
static void test_resume(void)
{
    /* A suspend takes the card away under the open file: the read fails,
       and is made again from the start after the resume. */
    unsigned opened=atomic_load(&file_opens);
    gate(0);assert(!audio_request_movie_voice(0));wait_gate();
    audio_note_suspend();atomic_store(&fail_next_read,0);audio_note_resume();release_gate();wait_ready();
    assert(atomic_load(&file_opens)==opened+2 && samples()==8192*32);
    audio_free_movie_voice();wait_idle();assert_none();
    /* A pass that came through a suspend is not kept either, as with the
       radio reader: the file is read once more. */
    opened=atomic_load(&file_opens);
    gate(0);assert(!audio_request_movie_voice(0));wait_gate();
    audio_note_suspend();audio_note_resume();release_gate();wait_ready();
    assert(atomic_load(&file_opens)==opened+2 && samples()==8192*32);
    audio_free_movie_voice();wait_idle();assert_none();
    /* While suspended nothing is opened; the request waits for the resume. */
    opened=atomic_load(&file_opens);audio_note_suspend();
    assert(!audio_request_movie_voice(1));sceKernelDelayThread(60000);
    assert(atomic_load(&file_opens)==opened && !audio_movie_voice_ready() && !audio_movie_voice_failed());
    audio_note_resume();wait_ready();assert(atomic_load(&file_opens)==opened+1 && samples()==128*32);
    audio_free_movie_voice();wait_idle();assert_none();
}
static void test_synchronous_load(void)
{
    /* The title's own voice is still read by its caller, and takes the
       place of a read in flight. */
    unsigned game=atomic_load(&game_thread_opens);
    assert(!audio_request_movie_voice(0));
    assert(!audio_load_movie_voice(1));assert(audio_movie_voice_ready() && samples()==128*32);
    assert(atomic_load(&game_thread_opens)==game+1);
    wait_idle();assert(samples()==128*32 && !audio_movie_voice_failed());
    assert(audio_load_movie_voice(184)==-1 && audio_movie_voice_ready());
    atomic_store(&fail_open,1);assert(audio_load_movie_voice(1)==-2);atomic_store(&fail_open,-1);assert_none();
}
int main(void)
{
    /* Synthetic unity gain; no original table is needed for ownership. */
    memset(MANATEE_SEND,15,sizeof MANATEE_SEND);
    for(unsigned i=0;i<256;i++)AICA_TL_GAIN[i]=32768;
    fixture(0,8192,0);fixture(1,128,0);fixture(2,4,1);
    audio_init(NULL);audio_reverb_enable(0);
    test_no_reader();test_request_then_start();test_request_with_start();test_cancel_and_replace();
    test_failures();test_resume();test_synchronous_load();
    /* Shutdown with a read in flight waits for the reader, then joins it. */
    gate(0);assert(!audio_request_movie_voice(0));wait_gate();assert(!audio_shutdown());
    release_gate();int done=0;for(unsigned i=0;i<5000 && !done;i++){done=audio_shutdown();if(!done)sceKernelDelayThread(1000);}
    assert(done && !test_thread_created && atomic_load(&file_opens)==atomic_load(&file_closes));
    puts("movie voice reader: no game-thread I/O for a request; start, cancel, replace, errors, resume and shutdown passed");return 0;
}
