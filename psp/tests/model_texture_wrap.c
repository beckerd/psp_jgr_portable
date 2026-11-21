/* A texture can serve both a clamped body panel and a horizontally tiled
   trim. The shared binding may still clamp V. Generated coordinates keep
   their original runtime sampler. Exercise both texture-storage layouts. */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "charanim.h"
#include <pspgu.h>
#include "../src/char_texture_wrap.inc"

static void check(int paged)
{
    JgcHeader h={.n_tex=4,.n_batches=4,.n_verts=12};
    JgcBatch batches[4]={{.n_vert=3,.n_idx=3,.tex=0},{.vert_off=3,.n_vert=3,.n_idx=3,.tex=1},
        {.vert_off=6,.n_vert=3,.n_idx=3,.tex=1},{.vert_off=9,.n_vert=3,.n_idx=3,.tex=2,.flags=2048}};
    JgcTex textures[4]={{.w=16,.h=8},{.w=16,.h=8},{.w=16,.h=8},{.w=16,.h=8}};
    float uv[12][2]={{-.01f,1.01f},{0,0},{1,1},{0,0},{1,0},{0,1},{0,0},{2,0},{0,1}};
    CharBatchGeometry geometry[4]={0};
    unsigned char texture_data[1024+128]={0};
    unsigned char *parts[]={texture_data,texture_data,texture_data,NULL};
    Chars c={.h=&h,.tex=textures,.batch=batches,.verts=uv,.vert_stride=sizeof uv[0],
        .texture_data=texture_data};
    if(paged){
        c.texture_metadata=calloc(1,sizeof textures+4);assert(c.texture_metadata);
        c.texture_parts=parts;
        c.tex=(JgcTex *)c.texture_metadata;memcpy(c.tex,textures,sizeof textures);
        for(unsigned i=0;i<4;i++)geometry[i].vertices=(unsigned char *)(uv+batches[i].vert_off);
        c.geometry=geometry;c.verts=NULL;
    }
    assert(char_clut_blocks(&c,0)==32);
    texture_data[127]=113;
    prepare_char_samplers(&c);prepare_char_samplers(&c);
    assert(char_clut_blocks(&c,0)==15 && char_clut_blocks(&c,2)==15);
    assert(char_clut_blocks(&c,3)==(paged ? 32u:15u));
    texture_data[127]=249;
    prepare_char_samplers(&c);assert(char_clut_blocks(&c,1)==32);
    assert(char_model_wrap(&c,0)==(CHAR_CLAMP_U|CHAR_CLAMP_V));
    assert(char_model_wrap(&c,1)==CHAR_CLAMP_V && char_model_wrap(&c,2)==0);
    assert(!memcmp(c.tex,textures,sizeof textures));
    char_set_wrap(char_model_wrap(&c,1));assert(gu.wrap_u==GU_REPEAT && gu.wrap_v==GU_CLAMP);
    assert(char_wrap_ge(char_model_wrap(&c,1))==0x100);
    free(c.texture_metadata);
}

static void check_authored_skin(const char *path)
{
    FILE *f=fopen(path,"rb");assert(f);
    JgcHeader h;assert(fread(&h,sizeof h,1,f)==1 && h.n_tex>8);
    JgcTex skin;assert(!fseek(f,h.off_tex+8*sizeof skin,SEEK_SET) && fread(&skin,sizeof skin,1,f)==1);
    unsigned pixels=skin.w*skin.h;assert(skin.w==256 && skin.h==256);
    unsigned char *data=malloc(1024+pixels);assert(data);
    assert(!fseek(f,skin.off_clut,SEEK_SET) && fread(data,1024,1,f)==1);
    assert(!fseek(f,skin.off_pix,SEEK_SET) && fread(data+1024,pixels,1,f)==1);
    fclose(f);
    skin.off_clut=0;skin.off_pix=1024;
    h=(JgcHeader){.n_tex=1,.n_batches=1,.n_verts=3};
    JgcBatch batch={.n_vert=3,.n_idx=3};
    float uv[][2]={{-1,-1},{1,0},{0,2}};
    Chars c={.h=&h,.tex=&skin,.batch=&batch,.verts=uv,.vert_stride=sizeof uv[0],.texture_data=data};
    prepare_char_samplers(&c);assert(char_model_wrap(&c,0)==(CHAR_CLAMP_U|CHAR_CLAMP_V));
    batch.flags=2048;
    prepare_char_samplers(&c);assert(!char_model_wrap(&c,0));
    batch.flags=0;
    data[1024+pixels-1]^=1; /* Same dimensions and palette, different artwork. */
    prepare_char_samplers(&c);assert(!char_model_wrap(&c,0));
    free(c.texture_metadata);free(data);
}

int main(int argc,char **argv)
{
    check(0);check(1);
    if(argc==2)check_authored_skin(argv[1]);
    puts("model texture wrap checks passed");return 0;
}
