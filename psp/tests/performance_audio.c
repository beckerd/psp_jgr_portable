/* Real decoder/envelope state and converted gain tables, compared with the
   old OSB loop and the unchanged sample-at-a-time SMSB implementation. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/audio_job.c"
#define TEST_REFERENCE_AUDIO
#include "performance_reference.inc"
static unsigned rng=73;
static unsigned random_u(void){rng=rng*1664525u+1013904223u;return rng;}
static unsigned char wave[8192],sequence[1];
static SmsbEnvelope envelope(unsigned mode)
{
    SmsbEnvelope e;
    smsb_envelope_start(&e,random_u()&65535,random_u()&0x3fff,random_u()&0x7bff);
    e.value=(int)(random_u()%(960u<<16));e.state=mode%5;return e;
}
static OsbProgram program(unsigned mode)
{
    return (OsbProgram){.samples=wave,.length=17+random_u()%3900,.loop_start=random_u()%17,
        .step=128+random_u()%6000,.control=(mode&1 ? 256:0)|(mode&2 ? 512:0),
        .dsp=((random_u()%16)<<4)|(mode&4 ? 3:0)};
}
int main(void)
{
    extern int source_data_audio_spatial_tables_load(void),source_data_smsb_tables_load(void);
    assert(!source_data_audio_spatial_tables_load() && !source_data_smsb_tables_load());
    for(unsigned i=0;i<sizeof wave;i++)wave[i]=(unsigned char)random_u();
    unsigned gain_checks=0,frames=0,osb_frames=0;
    static const unsigned attenuation[16]={255,112,104,96,88,80,72,64,56,48,40,32,24,16,8,0};
    for(unsigned level=0;level<16*32;level++)for(unsigned send=0;send<16;send++) {
        SourceAicaGainCache cache={0};unsigned reg=((level/32)<<8)|(level%32);
        for(unsigned tl=0;tl<512;tl++) {
            source_aica_cached_gains(&cache,reg,tl,send<<4);
            unsigned want[2];source_aica_gains(reg,(tl>255 ? 255:tl)<<8,want);
            unsigned wet=tl+attenuation[send]<255 ? AICA_TL_GAIN[tl+attenuation[send]]:0;
            assert(cache.stereo[0]==want[0] && cache.stereo[1]==want[1] && cache.wet==wet);
            for(int sample=-32768;sample<=32767;sample+=32767)assert(source_aica_dsp(sample,tl,send)==(int)(((int64_t)sample*wet)>>11));
            SourceAicaGainCache before=cache;source_aica_cached_gains(&cache,reg,tl,send<<4);assert(!memcmp(&before,&cache,sizeof cache));gain_checks++;
        }
    }
    for(unsigned trial=0;trial<400;trial++) {
        AudioJobOsb a={0},b;
        OsbProgram p=program(trial);osb_start(&a.voice,&p);
        a.envelope=envelope(trial);a.level=((random_u()%16)<<8)|(random_u()%32);a.total=(random_u()%256)<<8;b=a;
        float dry[256][2]={0},ref[256][2]={0};int send[256]={0},refsend[256]={0};
        unsigned n=trial%256+1;
        mix_osb(&a,dry,send,n,trial&1);reference_mix_osb(&b,ref,refsend,n,trial&1);
        assert(!memcmp(&a,&b,sizeof a) && !memcmp(dry,ref,sizeof dry) && !memcmp(send,refsend,sizeof send));osb_frames+=n;
    }
    for(unsigned trial=0;trial<200;trial++) {
        Smsb a={0},b;a.sequence=sequence;a.sample_clock=trial%44;a.skips=trial%2 ? 440:0;a.divider=trial%4;
        for(unsigned i=0;i<SMSB_VOICES;i++) {
            SmsbVoice *v=a.voices+i;OsbProgram p=program(trial+i);osb_start(&v->sample,&p);
            v->envelope=envelope(i);v->level=((random_u()%16)<<8)|(random_u()%32);v->total=(random_u()%256)<<8;v->active=1;
        }
        b=a;
        for(unsigned block=0;block<16;block++) {
            int out[257][3],ref[257][3];unsigned n=1+random_u()%257;
            smsb_next_buffer(&a,out,n);
            for(unsigned i=0;i<n;i++){smsb_next(&b,&ref[i][0],&ref[i][1]);ref[i][2]=b.dsp_input;}
            assert(!memcmp(out,ref,n*sizeof *out));assert(!memcmp(&a,&b,sizeof a));frames+=n;
        }
    }
    printf("audio kernel checks passed: %u gain combinations, %u OSB frames, %u SMSB frames; exact samples and state\n",gain_checks,osb_frames,frames);
}
