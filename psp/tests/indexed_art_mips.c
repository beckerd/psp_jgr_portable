#include "indexed_art_mips.h"
#include <assert.h>
#include <stdio.h>

static uint32_t seed=33;
static unsigned byte_sample(void)
{seed=1664525u*seed+1013904223u;return seed>>24;}

/* Linear scan of GE blocks, independent of the filter's address arithmetic. */
static void transfer(unsigned char *tiled,unsigned char *linear,unsigned width,int write)
{
    for(unsigned by=0;by<width;by+=8)for(unsigned bx=0;bx<width;bx+=16){
        for(unsigned y=0;y<8 && by+y<width;y++)for(unsigned x=0;x<16 && bx+x<width;x++){
            unsigned char *index=linear+(by+y)*width+bx+x;
            if(write)tiled[16*y+x]=*index;
            else *index=tiled[16*y+x];
        }
        tiled+=128;
    }
}

static void check(unsigned width,unsigned colors)
{
    unsigned char palette[256][4],input[128*128],output[128*128],src[sizeof input],dst[sizeof input];
    int reference[256][4];
    IndexedArtPalette map;
    for(unsigned i=0;i<colors;i++){
        for(unsigned k=0;k<4;k++)palette[i][k]=(unsigned char)byte_sample();
        if(i<2)palette[i][3]=i ? 255:0;
        for(unsigned k=0;k<3;k++)reference[i][k]=(palette[i][k]*palette[i][3]+127)/255;
        reference[i][3]=palette[i][3];
    }
    for(unsigned i=0;i<width*width;i++)input[i]=(unsigned char)(byte_sample()%colors);
    memset(src,0x85,sizeof src);memset(dst,0xba,sizeof dst);
    transfer(src,input,width,1);
    indexed_art_palette(&map,palette[0],colors);
    indexed_art_half(&map,src,dst,width);
    unsigned half=width/2;
    transfer(dst,output,half,0);
    for(unsigned y=0;y<half;y++)for(unsigned x=0;x<half;x++){
        int avg[4]={0};
        for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++){
            unsigned entry=input[(2*y+j)*width+2*x+i];
            for(unsigned k=0;k<4;k++)avg[k]+=reference[entry][k];
        }
        unsigned chosen=output[y*half+x];
        assert(chosen<colors);
        int best=8*255*255,actual=-1;
        for(unsigned i=0;i<colors;i++){
            int error=0;
            for(unsigned k=0;k<4;k++){
                int delta=reference[i][k]-(avg[k]+2)/4;
                error+=delta*delta*(k==3 ? 4:1);
            }
            if(error<best)best=error;
            if(i==chosen)actual=error;
        }
        assert(actual==best);
    }
    unsigned size=((half+15)/16)*((half+7)/8)*128;
    assert(dst[size]==0xba);
}

int main(void)
{
    check(128,256);check(64,125);check(32,16);check(8,4);check(2,1);
    puts("indexed artwork mip checks passed");
    return 0;
}
