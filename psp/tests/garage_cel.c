/* Compare the ordered vertices of the expanded and indexed garage cel draws. */
#include <assert.h>
#include <stdio.h>
#define CHAR_GE_SKINNING 1
#define JGR_TEST_GARAGE_RENDER_LIST 1
#define JGR_CEL_NATIVE_SPLIT 1
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#include "../src/charanim.c"
#include "garage_light.h"

int gfx_room_list_active;

static DrawVert emitted[72];
static unsigned draws,emitted_count;

static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(primitive==GU_TRIANGLES && count%3==0);
    assert((format&~GU_INDEX_16BIT)==(VFMT&~GU_INDEX_16BIT));
    assert(emitted_count+count<=sizeof emitted/sizeof emitted[0]);
    const unsigned short *order=indices;
    const DrawVert *vertex=vertices;
    for(int i=0;i<count;i++)emitted[emitted_count++]=vertex[order ? order[i]:i];
    draws++;
}

static void render(Chars *bank,JgcChar *model,const unsigned short *indices,int room)
{
    float matrices[1][16];
    m_ident(matrices[0]);
    gfx_room_list_active=room;
    draws=emitted_count=gu_used=0;
    DrawVert *posed=skin_batch(bank,model,bank->batch,matrices);
    assert(posed==cached_skin_vertices && cel_values);
    draw_skin(bank,bank->batch,posed,indices);
    assert(emitted_count==sizeof emitted/sizeof emitted[0]);
}

int main(void)
{
    /* Alternate uncut triangles with every ordering of a mixed-light triangle. */
    const unsigned masks[]={0,1,7,2,0,3,7,4,0,5,7,6};
    unsigned short indices[sizeof masks/sizeof masks[0]*3];
    struct { SkinVert skin; float normal[3]; } vertices[6];
    for(unsigned i=0;i<6;i++) {
        vertices[i].skin=(SkinVert){.x=i+1,.y=(i*i)%7,.z=1.f/(i+1),.pad=1,
            .u=i*.23f,.v=i*.33f,.color=0xc0955b3au+i*0x030201};
        vertices[i].normal[0]=0;
        vertices[i].normal[1]=i<3 ? 1.f:-1.f;
        vertices[i].normal[2]=i*.034f;
    }
    for(unsigned i=0;i<sizeof masks/sizeof masks[0];i++)
        for(unsigned j=0;j<3;j++)indices[3*i+j]=j+3*((masks[i]>>j)&1);

    JgcHeader header={0};
    JgcChar model={.nbones=1};
    JgcBatch batch={.n_vert=6,.n_idx=sizeof indices/sizeof indices[0],.flags=2<<12};
    Chars bank={.verts=vertices,.vert_stride=sizeof vertices[0],.h=&header,.batch=&batch};
    DrawVert reference[sizeof emitted/sizeof emitted[0]];
    chars_source_lighting(0);
    garage_light_begin();
    render(&bank,&model,indices,0);
    memcpy(reference,emitted,sizeof reference);
    size_t old_bytes=gu_used;
    unsigned old_draws=draws;
    render(&bank,&model,indices,1);
    garage_light_end();

    assert(!memcmp(reference,emitted,sizeof reference));
    assert(old_draws>1 && draws==1 && gu_used<old_bytes);
    printf("garage cel checks passed (%u to %u draws, %zu to %zu vertex/index bytes)\n",
           old_draws,draws,old_bytes,gu_used);
    return 0;
}
