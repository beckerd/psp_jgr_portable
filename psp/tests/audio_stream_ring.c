/* Compare buffer reads with the original single-frame consumer, including
   the first empty fetch after EOF, muted playback and a power interruption. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/audio.c"
#if JGR_AUDIO_ME
#define AUDIO_ME_TEST_HOOK() ((void)0)
#include "audio_me_transport_test.inc"
#endif

static int interrupt_copy;
static void *copy_then_suspend(void *dst,const void *src,size_t size)
{
    void *result=memcpy(dst,src,size);
    if(interrupt_copy){interrupt_copy=0;stream_suspend();}
    return result;
}
#define memcpy copy_then_suspend
#include "../src/stream.c"
#undef memcpy

typedef struct {int pos,slot,active,ready[NBUF];} Cursor;
static Cursor snapshot(void)
{
    Cursor c={rd_pos,rd_buf,have_music};
    for(unsigned i=0;i<NBUF;i++)c.ready[i]=filled[i];
    return c;
}
static void check(unsigned frames)
{
    short expected[1024][2],actual[1024][2];
    Cursor c=snapshot();
    unsigned read=0,nonzero=0,missed=0,peak=0;
    for(unsigned i=0;i<frames;i++) {
        if(music_paused || !c.active)continue;
        if(power_suspended || !c.ready[c.slot]) {
            if(music_gain>0)missed++;
            if(!power_suspended && exhausted)c.active=0;
            continue;
        }
        int left=sbuf[c.slot][2*c.pos],right=sbuf[c.slot][2*c.pos+1];
        expected[read][0]=left;expected[read++][1]=right;
        if(music_gain>0) {
            nonzero+=left || right;
            if((unsigned)abs(left)>peak)peak=(unsigned)abs(left);
            if((unsigned)abs(right)>peak)peak=(unsigned)abs(right);
        }
        if(++c.pos==bufused[c.slot]){c.ready[c.slot]=0;c.slot=(c.slot+1)%NBUF;c.pos=0;}
    }
    assert(audio_read_music(actual,frames)==read);
    assert(!memcmp(expected,actual,read*sizeof *actual));
    Cursor after=snapshot();
    assert(c.pos==after.pos && c.slot==after.slot && c.active==after.active);
    assert(!memcmp(c.ready,after.ready,sizeof c.ready));
#if JGR_RUNTIME_REPORTS
    MusicProfile profile;
    audio_music_profile(&profile);
    assert(profile.frames==(music_gain>0 ? read:0) && profile.underruns==missed);
    assert(profile.nonzero_frames==(JGR_DIAGNOSTICS ? nonzero:0));
    assert(profile.input_peak==(JGR_DIAGNOSTICS ? peak:0));
#endif
}
int main(void)
{
    for(unsigned b=0;b<NBUF;b++)for(unsigned i=0;i<SBUF_FRAMES;i++) {
        sbuf[b][2*i]=i%11 ? (short)(b*1543+i*13):0;
        sbuf[b][2*i+1]=i%11 ? (short)(i*23-b*2593):0;
    }
    rd_buf=NBUF-1;rd_pos=SBUF_FRAMES-5;filled[rd_buf]=1;bufused[rd_buf]=SBUF_FRAMES;
    filled[0]=1;bufused[0]=9;filled[1]=1;bufused[1]=1024;have_music=1;music_gain=1;
    sbuf[0][2]=-32768;
    check(0);check(10);
    music_paused=1;check(64);music_paused=0;
    music_gain=0;check(32);music_gain=1;check(1024);
    check(64); /* A live underrun can resume with the next published slot. */
    filled[2]=1;bufused[2]=7;
    stream_suspend();check(64);stream_resume();
    short out[64][2];unsigned missing;interrupt_copy=1;
    assert(stream_read_pcm(out,64,&missing)==0 && missing==64 && !rd_pos && filled[2]);
    stream_resume();exhausted=1;check(7);assert(have_music);check(64);assert(!have_music);
    check(64);
    have_music=1;filled[3]=1;bufused[3]=4;check(64);assert(!have_music);

    /* A short last chunk must leave silence throughout the actual callback,
       even when its destination or the previous ME transaction held music. */
#if JGR_AUDIO_ME
    audio_me_init();memset(mix_job->music,0x57,sizeof mix_job->music);
#endif
    short final[1024][2];memset(final,0x72,sizeof final);
    have_music=1;filled[4]=1;bufused[4]=73;music_volume=.5f;
    audio_cb(final,1024,NULL);
    for(unsigned i=0;i<1024;i++)for(unsigned ch=0;ch<2;ch++) {
        int sample=i<73 ? sbuf[4][2*i+ch]:0;
        assert(final[i][ch]==(short)(sample*(1.f/32768.f)*.5f*28000.f));
    }
    puts("music ring PCM, cursor, pause, power, EOF and telemetry checks passed");
    return 0;
}
