/* Real decoder/envelope state and converted gain tables, compared with the
   old OSB loop and the unchanged sample-at-a-time SMSB implementation. */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "../src/smsb.h"
static unsigned sequencer_mix_calls;
static void count_sequence_mix(Smsb *bank,int (*out)[3],unsigned frames)
{
    sequencer_mix_calls++;
    smsb_next_buffer(bank,out,frames);
}
#define smsb_next_buffer count_sequence_mix
#include "../src/audio_job.c"
#undef smsb_next_buffer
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

static void check_delay_decode(void)
{
    for(unsigned word=0;word<=UINT16_MAX;word++) {
        unsigned exponent=(word>>11)&15, sign=word>>15;
        unsigned bits=((word&2047)<<11)|(sign<<22)|(sign<<23);
        if(exponent<12)bits^=1u<<22;
        else exponent=11;
        int value=(int)bits-(sign ? 1<<24:0);
        assert(source_reverb_unpack(word)==(value>>exponent));
    }
}

/* Compare the full mixer's selected banks with the scalar sequencer on every
   sample, including clocks, the last DSP send, and samples after wake-up. */
static unsigned check_bank_callback(AudioMixJob *job,unsigned frames)
{
    Smsb reference[3];
    memcpy(reference,job->input.sequences,sizeof reference);
    job->count=frames;
    assert(audio_mix_job_execute(job)==(int)(0x4d49584au^job->serial^frames));
    unsigned audible=0;
    for(unsigned i=0;i<frames;i++) {
        int left=0,right=0;
        for(unsigned bank=0;bank<3;bank++) {
            int l,r;
            smsb_next(&reference[bank],&l,&r);
            left+=l;right+=r;
        }
        assert(job->pcm[i][0]==(short)(left*(28000.f/32768.f)));
        assert(job->pcm[i][1]==(short)(right*(28000.f/32768.f)));
        audible+=left!=0 || right!=0;
    }
    assert(!memcmp(reference,job->output.sequences,sizeof reference));
    memcpy(job->input.sequences,job->output.sequences,sizeof reference);
    return audible;
}

static void check_idle_banks(void)
{
    /* A minimal SMSB stream selects program 7 and ends on the next IRQ. */
    static const unsigned char cue[40]={
        'S','M','S','B',[12]=1,[16]=20,[20]='S','M','S','D',
        [24]=136,[28]=0xf4,1,[32]=0xc0,7,4,0x83,'E','N','D','B'
    };
    static AudioMixJob job;
    static ReverbStorage reverb;
    Smsb input[3]={0},output[3];
    input[0]=(Smsb){.sequence=cue,.sequence_size=sizeof cue,.allowed_programs=1,
        .sample_clock=43,.divider=3,.skips=440,.irq=UINT_MAX,.dsp_input=99};
    input[0].streams[0].clock=UINT_MAX-5;
    input[0].streams[1].clock=UINT_MAX-7;
    input[1].dsp_input=37; /* unbound slot between two loaded banks */
    input[2]=input[0];
    job.input.sequences=input;job.output.sequences=output;job.storage=&reverb;
    job.input.sequence_count=job.sequence_capacity=3;
    static const unsigned counts[]={0,1,43,44,64,65,1023,1024};
    for(unsigned i=0;i<sizeof counts/sizeof *counts;i++)
        assert(!check_bank_callback(&job,counts[i]));
    assert(sequencer_mix_calls==0);

    /* Queue a future event on slot 1. Only that bank needs this mix block. */
    assert(!smsb_start(input+2,1,0));
    assert(!check_bank_callback(&job,AUDIO_JOB_BLOCK) && sequencer_mix_calls==1);
    /* A different bank's final voice can sound after both streams stop. */
    OsbProgram tone={.samples=wave,.length=128,.step=1024,.dsp=15<<4};
    SmsbVoice *tail=&input[0].voices[SMSB_VOICES-1];
    osb_start(&tail->sample,&tone);
    tail->active=1;tail->level=15<<8;
    tail->envelope=(SmsbEnvelope){.state=3,.release=1};
    assert(check_bank_callback(&job,64)>0 && tail->active);
    assert(check_bank_callback(&job,1024)>0 && !tail->active);
    assert(input[2].streams[1].ended && input[2].streams[1].program==7);
    assert(sequencer_mix_calls>0);
    sequencer_mix_calls=0;
    assert(!check_bank_callback(&job,1024) && sequencer_mix_calls==0);
}
int main(void)
{
    extern int source_data_audio_spatial_tables_load(void),source_data_smsb_tables_load(void);
    check_delay_decode();
    assert(!source_data_audio_spatial_tables_load() && !source_data_smsb_tables_load());
    for(unsigned i=0;i<sizeof wave;i++)wave[i]=(unsigned char)random_u();
    check_idle_banks();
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
