/* Every model of the prepared banks named on the command line through the
   ordinary posed draw, outside the player's and the pedestrians' scopes, as
   the ordered triangles the chip draws with the state each is drawn in.
   Built twice, with JGR_ACTOR_STRIPS 0 and 1: the two programs must print
   the same lines (test_actor_strips.py). Strip runs may change how a
   packet's indices are written, never a triangle, its order or its state. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#define CHAR_GE_SKINNING 1
#define JGR_TEST_GUM_MODEL 1
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#include "charanim.c"
static uint64_t digest;static unsigned recorded;
static unsigned long submitted;
static const unsigned char *bank_base;static size_t bank_size;
static void bytes(const void *p,size_t n){const unsigned char *b=p;while(n--)digest=(digest^*b++)*UINT64_C(1099511628211);}
/* An address inside the bank counts as its offset, so that two programs
   agree; one outside it by what it holds. */
static void place(const void *p,size_t content)
{
    const unsigned char *b=p;
    if(!p){bytes("null",4);return;}
    if(b>=bank_base && b<bank_base+bank_size){uint64_t at=(uint64_t)(b-bank_base);bytes(&at,sizeof at);return;}
    bytes("out",3);if(content)bytes(p,content);
}
/* Any primitive and index width as triangles: a strip's odd triangles have
   their first two corners exchanged. */
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(primitive==GU_TRIANGLES || primitive==GU_TRIANGLE_STRIP);
    unsigned weight=((unsigned)format>>9)&3u,stride=24u;
    if(weight){assert(weight==1u);stride+=((((unsigned)format>>14)&7u)+1u+3u)&~3u;}
    unsigned kind=(unsigned)format&(3u<<11),width=!indices ? 0u:kind==(1u<<11) ? 1u:2u;
    assert(indices ? kind==(1u<<11) || kind==(2u<<11):1);
    assert(primitive==GU_TRIANGLES ? !(count%3):count>=3);
    unsigned triangles=primitive==GU_TRIANGLES ? (unsigned)count/3u:(unsigned)count-2u;
    submitted+=(unsigned)count;
    unsigned plain=(unsigned)format&~(3u<<11);
    for(unsigned t=0;t<triangles;t++) {
        unsigned char tri[3*32];
        for(unsigned k=0;k<3;k++) {
            unsigned at=primitive==GU_TRIANGLES ? t*3u+k:k==2u ? t+2u:(t&1u) ? t+1u-k:t+k;
            unsigned index=width==1u ? ((const unsigned char *)indices)[at]:width==2u ? ((const unsigned short *)indices)[at]:at;
            memcpy(tri+k*stride,(const unsigned char *)vertices+index*stride,stride);
        }
        bytes(&plain,sizeof plain);bytes(gu.enabled,sizeof gu.enabled);bytes(&gu.depthmask,sizeof gu.depthmask);
        bytes(&gu_depthoffset,sizeof gu_depthoffset);
        if(gu.enabled[GU_CULL_FACE])bytes(&gu.frontface,sizeof gu.frontface);
        if(gu.enabled[GU_BLEND]) {
            bytes(&gu.op,sizeof gu.op);bytes(&gu.src,sizeof gu.src);bytes(&gu.dst,sizeof gu.dst);
            bytes(&gu.sf,sizeof gu.sf);bytes(&gu.df,sizeof gu.df);
        }
        if(gu.enabled[GU_ALPHA_TEST])bytes(gu_alpha,sizeof gu_alpha);
        if(gu.enabled[GU_TEXTURE_2D]) {
            bytes(&gu.texmode,sizeof gu.texmode);place(gu.texture,0);
            bytes(&gu.texwidth,sizeof gu.texwidth);bytes(&gu.texheight,sizeof gu.texheight);
            bytes(&gu.texstride,sizeof gu.texstride);bytes(&gu.minfilter,sizeof gu.minfilter);
            bytes(&gu.magfilter,sizeof gu.magfilter);bytes(gu_uv_offset,sizeof gu_uv_offset);
            bytes(&gu.maxmips,sizeof gu.maxmips);bytes(&gu.levelmode,sizeof gu.levelmode);
            bytes(&gu.levelbias,sizeof gu.levelbias);
            for(int level=1;level<=gu.maxmips;level++) {
                bytes(&gu.mipwidth[level],sizeof gu.mipwidth[level]);bytes(&gu.mipheight[level],sizeof gu.mipheight[level]);
                bytes(&gu.mipstride[level],sizeof gu.mipstride[level]);place(gu.miptexture[level],0);
            }
            if(gu.texmode==GU_PSM_T8 || gu.texmode==GU_PSM_T4) {
                bytes(gu_clut_mode,sizeof gu_clut_mode);bytes(&gu_clut_blocks,sizeof gu_clut_blocks);
                place(gu_clut,(size_t)gu_clut_blocks*8u*(gu_clut_mode[0]==3 ? 4u:2u));
            }
        }
        bytes(gu_matrices,sizeof gu_matrices);
        if(weight)bytes(gu_bones,sizeof gu_bones);
        bytes(tri,3u*stride);recorded++;
    }
}
static void record_reset(void)
{
    memset(&gu,0,sizeof gu);memset(gu_bones,0,sizeof gu_bones);
    memset(gu_matrices,0,sizeof gu_matrices);memset(gu_alpha,0,sizeof gu_alpha);
    memset(gu_clut_mode,0,sizeof gu_clut_mode);gu_clut=NULL;gu_clut_blocks=0;gu_depthoffset=0;
    memset(gu_uv_offset,0,sizeof gu_uv_offset);gu_used=0;
    memset(gum_matrices,0,sizeof gum_matrices);memset(gum_dirty,0,sizeof gum_dirty);
    gum_mode=GU_MODEL;gum_depth=0;sceGumLoadIdentity();sceGumUpdateMatrix();
    recorded=0;digest=UINT64_C(1469598103934665603);
}
/* The two skinned bank formats. A JGC1 bank has no bone owners in its
   records and never becomes a packet. */
static int load(Chars *c,const char *name)
{
    memset(c,0,sizeof *c);FILE *f=fopen(name,"rb");assert(f);
    fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    c->base=malloc((size_t)n);assert(c->base && fread(c->base,1,(size_t)n,f)==(size_t)n);fclose(f);
    c->h=(void *)c->base;JgcHeader *h=c->h;
    if(n<(long)sizeof *h || (memcmp(h->magic,"JGC2",4) && memcmp(h->magic,"JGC3",4))){free(c->base);return 0;}
    bank_base=c->base;bank_size=(size_t)n;
    c->chars=(void *)(c->base+h->off_chars);c->bones=(void *)(c->base+h->off_bones);c->batch=(void *)(c->base+h->off_batches);
    c->verts=c->base+h->off_verts;c->idx=(void *)(c->base+h->off_idx);c->tex=(void *)(c->base+h->off_tex);
    c->motions=(void *)(c->base+h->off_motions);c->vert_stride=!memcmp(h->magic,"JGC3",4) ? 40:28;
    return 1;
}
int main(int argc,char **argv)
{
    unsigned banks=0;
    for(int a=1;a<argc;a++) {
        Chars c;const char *slash=strrchr(argv[a],'/');const char *bank=slash ? slash+1:argv[a];
        if(!load(&c,argv[a]))continue;
        banks++;
        for(unsigned ci=0;ci<c.h->n_chars;ci++) {
            /* a model without motions has its rest pose only */
            unsigned poses=c.chars[ci].nmotions ? 3u:1u;
            for(unsigned pose=0;pose<poses;pose++)for(unsigned fade=0;fade<2;fade++)for(unsigned pass=0;pass<2;pass++) {
                /* pass 1 draws from the packets pass 0 built */
                chars_frame_begin();record_reset();
                chars_fade_begin(fade ? .43f:1.f);
                chars_draw_one(&c,(int)ci,1.f,2.f,3.f,.37f,(int)pose,(float)pose*3.25f);
                chars_fade_end();chars_frame_end();
                printf("%s %u pose %u fade %u pass %u: %016llx %u\n",bank,ci,pose,fade,pass,(unsigned long long)digest,recorded);
            }
        }
        forget_packets(&c);free(c.base);
    }
    fprintf(stderr,"banks %u indices %lu\n",banks,submitted);
    return 0;
}
