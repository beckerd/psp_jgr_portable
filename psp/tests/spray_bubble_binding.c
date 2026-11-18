/* Run the bubble draw against the prepared mesh and each size of selected art. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#define JGR_TEST_GUM_MODEL
#include "../src/spray_bubble.c"

static unsigned art_index, textured_draws;
static const unsigned short *art[3];
static size_t art_bytes[3];

static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    for(unsigned i=0;i<16;i++) {
        assert(gu_matrices[GU_MODEL][i]==(i%5==0));
        assert(gu_matrices[GU_VIEW][i]==(i%5==0));
    }
    if(!gu.enabled[GU_TEXTURE_2D])return;
    assert(primitive==GU_TRIANGLES && (format&GU_TEXTURE_32BITF)==GU_TEXTURE_32BITF && !indices);
    assert(gu.wrap_u==GU_CLAMP && gu.wrap_v==GU_CLAMP);
    assert(gu.texture==art[art_index] && gu.texmode==GU_PSM_4444);
    assert(gu.texheight==128 && gu.texwidth==gu.texstride);
    assert((size_t)gu.texstride*gu.texheight*sizeof(unsigned short)==art_bytes[art_index]);
    const BubbleBatch *batch=&bubble_batches[art_index][0];
    const BubbleVertex *drawn=vertices;
    assert(batch->texture==0 && count==(int)batch->count);
    for(int i=0;i<count;i++) {
        unsigned source=bubble_indices[art_index][batch->index+i]+batch->vertex;
        const BubbleVertex *original=&bubble_vertices[art_index][source];
        assert(drawn[i].u==original->u && drawn[i].v==original->v);
    }
    textured_draws++;
}

int main(int argc,char **argv)
{
    assert(argc==5 && !source_data_bubble_load_file(argv[1]));
    for(unsigned i=0;i<3;i++) {
        FILE *f=fopen(argv[2+i],"rb");
        assert(f && !fseek(f,0,SEEK_END));
        long bytes=ftell(f);
        assert(bytes>0);
        rewind(f);
        unsigned short *pixels=malloc(bytes);
        assert(pixels && fread(pixels,1,bytes,f)==(size_t)bytes);
        fclose(f);
        art[i]=pixels;
        art_bytes[i]=(size_t)bytes;
    }
    const float view[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float previous_model[16]={1,0,0,32,0,1,0,-16,0,0,1,8,0,0,0,1};
    for(art_index=0;art_index<3;art_index++) {
        ge_submit_model(previous_model);
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();
        SprayBubble bubble={.kind=(int)art_index+1,.scale=1,.head={0,0,-20}};
        spray_bubble_draw(&bubble,art,view);
        assert(textured_draws==art_index+1);
    }
    for(unsigned i=0;i<3;i++)free((void *)art[i]);
    return 0;
}
