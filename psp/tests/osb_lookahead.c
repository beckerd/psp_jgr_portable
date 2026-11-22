/* Decode the source wave linearly once, then play the resulting PCM at
   changing pitches. The reference never looks ahead in an ADPCM stream. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "osb.h"

enum { LENGTH = 8201, PAGES = (LENGTH*2 + OSB_SAMPLE_PAGE_SIZE-1) / OSB_SAMPLE_PAGE_SIZE };
static uint8_t linear[LENGTH*2], storage[PAGES][OSB_SAMPLE_PAGE_SIZE];
static const uint8_t *pages[PAGES];
static int pcm[LENGTH],quant[LENGTH];

static void decode_wave(int compressed)
{
    int step=127,previous=0;
    for(unsigned i=0;i<LENGTH;i++) {
        if(compressed) {
            unsigned nibble=(linear[i/2]>>(4*(i%2)))&15;
            previous=osb_adpcm(nibble,previous,&step);
        } else {
            previous=(int16_t)(linear[2*i]|((unsigned)linear[2*i+1]<<8));
        }
        pcm[i]=previous;quant[i]=step;
    }
}

static void check(unsigned length,unsigned loop,int compressed,int repeats,int paged)
{
    const unsigned steps[]={211,3501,0,1024,8192,33,2049};
    OsbProgram p={.samples=linear,.pages=paged?pages:NULL,.length=length,
        .loop_start=loop,.step=steps[0],.control=256*compressed+512*repeats};
    OsbVoice v;
    osb_start(&v,&p);
    unsigned pos=0,frac=0;
    int seen_loop=loop==0;
    for(unsigned i=0;i<3*length+40;i++) {
        int active=pos<length;
        unsigned current=active?pos:length-1,next=current+1<length?current+1:loop;
        assert(v.position==pos && v.fraction==frac && v.active==active);
        assert(v.sample==pcm[current] && v.quant==quant[current]);
        assert(v.next==pcm[next] && v.next_quant==quant[next]);
        assert(v.loop_saved==seen_loop);
        if(seen_loop) {
            assert(v.loop_sample==(loop?pcm[loop-1]:0));
            assert(v.loop_quant==(loop?quant[loop-1]:127));
        }
        if(!active){assert(osb_next(&v)==0);break;}
        int output=(pcm[current]*(int)(1024-frac)>>10)+(pcm[next]*(int)frac>>10);
        v.program.step=steps[(i/7)% (sizeof steps/sizeof steps[0])];
        unsigned phase=frac+v.program.step;
        frac=phase%1024;pos+=phase/1024;
        if(pos>=loop)seen_loop=1;
        if(pos>=length)pos=repeats ? loop+(pos-length)%(length-loop):length;
        assert(osb_next(&v)==output);
    }
}

int main(void)
{
    uint32_t seed=19;
    for(unsigned page=0;page<PAGES;page++)pages[page]=storage[PAGES-1-page];
    for(unsigned i=0;i<sizeof linear;i++) {
        seed=seed*1664525u+1013904223u;
        linear[i]=(uint8_t)(seed>>23);
        storage[PAGES-1-i/OSB_SAMPLE_PAGE_SIZE][i%OSB_SAMPLE_PAGE_SIZE]=linear[i];
    }
    const unsigned lengths[]={1,2,3,19,2049,LENGTH};
    for(int compressed=0;compressed<2;compressed++) {
        decode_wave(compressed);
        for(unsigned i=0;i<sizeof lengths/sizeof lengths[0];i++) {
            unsigned n=lengths[i],starts[]={0,n/2,n-1};
            for(unsigned j=0;j<sizeof starts/sizeof starts[0];j++)
                for(int repeats=0;repeats<2;repeats++)
                    for(int paged=0;paged<2;paged++)
                        check(n,starts[j],compressed,repeats,paged);
        }
    }
    puts("OSB lookahead checks passed");
}
