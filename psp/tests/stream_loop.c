/* Drive the actual reader, including its queued ME decoder and sleep/reopen.
   Each complete repetition must emit the exact PCM of the first traversal. */
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_decode.h"

static int test_delay(unsigned);
#define sceKernelDelayThread test_delay
#ifndef STREAM_TEST_SOURCE
#define STREAM_TEST_SOURCE "stream.c"
#endif
#include STREAM_TEST_SOURCE
#undef sceKernelDelayThread

static int use_me, power_phase;
static unsigned emitted, laps, reads, jobs;
static uint64_t digest, first_digest;
static unsigned prefix_mismatches;
static int16_t prefix[256][2];

int audio_decode_request(const unsigned char *data,unsigned blocks,int channels,
                         int c1,int c2,int state[2][2],short *pcm)
{
    unsigned occupied=0;
    for(unsigned i=0;i<NBUF;i++)occupied+=filled[i]!=0;
    assert(occupied>=3);
    if(!use_me)return 0;
    StreamDecodeJob j={.blocks=blocks,.channels=channels,.coefficient1=c1,.coefficient2=c2};
    assert(blocks<=STREAM_DECODE_BLOCKS);
    memcpy(j.input,data,blocks*18*channels);
    memcpy(j.history,state,sizeof j.history);
    stream_decode_execute(&j);
    memcpy(state,j.history,sizeof j.history);
    memcpy(pcm,j.pcm,blocks*32*2*sizeof *pcm);
    jobs++;
    return 1;
}

static int test_delay(unsigned us)
{
    (void)us;
    assert(++reads<100000 && !io_error && !exhausted);
    if(power_suspended){assert(reader_paused);stream_resume();return 0;}
    /* Let four chunks accumulate so the normal ME batching condition fires. */
    if(!filled[(rd_buf+3)%NBUF])return 0;
    short pcm[2048][2];
    unsigned missing, got=stream_read_pcm(pcm,2048,&missing);
    assert(got==2048 && !missing);
    for(unsigned i=0;i<got;i++,emitted++) {
        if(emitted<adx_loop_start)continue;
        unsigned n=(emitted-adx_loop_start)%(adx_loop_end-adx_loop_start);
        if(!n)digest=UINT64_C(14695981039346656037);
        if(n<256) {
            if(!laps)memcpy(prefix[n],pcm[i],sizeof prefix[n]);
            else if(memcmp(prefix[n],pcm[i],sizeof prefix[n]))prefix_mismatches++;
        }
        for(unsigned ch=0;ch<2;ch++)
            digest=(digest^(uint16_t)pcm[i][ch])*UINT64_C(1099511628211);
        if(n+1==adx_loop_end-adx_loop_start) {
            if(!laps)first_digest=digest;
            else if(digest!=first_digest){
                fprintf(stderr,"%s changed %u of the first 256 stereo samples at its loop.\n",music_file,prefix_mismatches);
                exit(2);
            }
            if(++laps==2){quit=1;break;}
        }
    }
    if(!power_phase && emitted>adx_loop_start+256){power_phase=1;stream_suspend();}
    return 0;
}

int main(int argc,char **argv)
{
    assert(argc==3 && strlen(argv[1])<sizeof music_file);
    strcpy(music_file,argv[1]);use_me=atoi(argv[2]);
    stream_set_chain(STREAM_FILE,NULL);
    reader_thread(0,NULL);
    assert(adx_has_loop && power_phase && laps==2 && (!use_me || jobs));
    printf("%s start=%u end=%u repeated_pcm=%016llx shared_jobs=%u\n",
           argv[1],adx_loop_start,adx_loop_end,(unsigned long long)first_digest,jobs);
    return 0;
}
