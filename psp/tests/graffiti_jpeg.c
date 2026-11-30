#include "graffiti_jpeg.h"
#include "graffiti_library.h"
#include "graffiti_texture_size.h"
#include "stb_image.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc,char **argv)
{
    assert(argc>=2);
    unsigned short *pixels=malloc(256*128*2);
    unsigned char *dist=malloc(256*128);
    assert(pixels && dist);
    if(argc==4){
        size_t budget=strtoul(argv[2],NULL,10);
        int expected=atoi(argv[3]);
        memset(pixels,0x55,32768);
        memset(dist,0xa7,16384);
        int actual=jgr_picture_decode(argv[1],0,pixels,dist,budget);
        assert(actual==expected);
        if(expected==GRAFFITI_ART_TOO_LARGE){
            for(int i=0;i<16384;i++)assert(pixels[i]==0x5555 && dist[i]==0xa7);
        }
        free(pixels);free(dist);return 0;
    }
    if(argc==3){
        assert(graffiti_jpeg_read(argv[1],0,pixels,dist)==-1);
        free(pixels);free(dist);return 0;
    }
    FILE *f=fopen(argv[1],"rb");assert(f);
    assert(!fseek(f,0,SEEK_END));long len=ftell(f);assert(len>0);
    rewind(f);unsigned char *input=malloc(len);assert(input);
    assert(fread(input,1,len,f)==(size_t)len);fclose(f);
    int width,height,components;
    unsigned char *original=stbi_load_from_memory(input,len,&width,&height,&components,3);
    assert(original && components==3);
    for(unsigned size=0;size<3;size++){
        assert(!graffiti_jpeg_read(argv[1],size,pixels,dist));
        unsigned w=graffiti_texture_width(size),logical=128u<<size;
        unsigned bw=width<(int)logical ? (unsigned)width:logical;
        unsigned bh=height<128 ? (unsigned)height:128;
        unsigned left=(logical-bw)/2,top=(128-bh)/2;
        for(unsigned y=0;y<128;y++)for(unsigned x=0;x<w;x++){
            unsigned lx=(2*x+1)*logical/(2*w),o=y*w+x;
            if(lx<left || lx>=left+bw || y<top || y>=top+bh){assert(!pixels[o]);continue;}
            unsigned sy=(2*(y-top)+1)*height/(2*bh);
            unsigned sx=(2*(lx-left)+1)*width/(2*bw);
            const unsigned char *rgb=original+3*(sy*width+sx);
            unsigned abgr=(15u<<12)|((rgb[2]>>4)<<8)|((rgb[1]>>4)<<4)|(rgb[0]>>4);
            int delta=0;
            for(int c=0;c<3;c++){int d=abs(rgb[c]-original[c]);if(d>delta)delta=d;}
            assert(abgr==pixels[o] && delta==dist[o]);
        }
    }
    stbi_image_free(original);free(input);free(pixels);free(dist);
    return 0;
}
