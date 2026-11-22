/* Compare effective ordered triangles, attributes, palettes and materials
   after the real PLAY renderer, including warm cache and recovery copies. */
#include <assert.h>
#include <stdint.h>
#define CHAR_GE_SKINNING 1
#define JGR_TEST_GUM_MODEL 1
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#include "charanim.c"
static uint64_t digest;
static unsigned submitted,triangles,slots,draws,index_bytes;
static void bytes(const void *p,unsigned n)
{const unsigned char *b=p;while(n--)digest=(digest^*b++)*UINT64_C(1099511628211);}
static DrawVert decode(const unsigned char *p,unsigned weights)
{
    unsigned wbytes=(weights+3u)&~3u;
    DrawVert v=*(const DrawVert *)(p+wbytes);
    if(weights) {
        float xyz[3]={0};
        for(unsigned b=0;b<weights;b++)if(p[b]) {
            assert(p[b]==128);const float *m=gu_bones[b];
            for(unsigned k=0;k<3;k++)xyz[k]+=m[k]*v.x+m[4+k]*v.y+m[8+k]*v.z+m[12+k];
        }
        v.x=xyz[0];v.y=xyz[1];v.z=xyz[2];
    }
    return v;
}
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(primitive==GU_TRIANGLES || primitive==GU_TRIANGLE_STRIP);
    unsigned weights=(format&GU_WEIGHT_8BIT) ? ((format>>14)&7)+1:0;
    unsigned stride=24+((weights+3)&~3u);const unsigned short *idx=indices;
    submitted+=count;draws++;index_bytes+=count*((format&GU_INDEX_8BIT) ? 1:2);slots+=primitive==GU_TRIANGLES ? count/3:count-2;
    for(unsigned i=primitive==GU_TRIANGLES ? 0:2;i<(unsigned)count;i+=primitive==GU_TRIANGLES ? 3:1) {
        unsigned at[3]={i,i+1,i+2};
        if(primitive==GU_TRIANGLE_STRIP){at[0]=i-2;at[1]=i-1;at[2]=i;if(i&1){at[0]=i-1;at[1]=i-2;}}
        DrawVert t[3];for(unsigned k=0;k<3;k++)t[k]=decode((const unsigned char *)vertices+(idx ? (format&GU_INDEX_8BIT ? ((const unsigned char *)idx)[at[k]]:idx[at[k]]):at[k])*stride,weights);
        if(!memcmp(t,t+1,sizeof *t) || !memcmp(t,t+2,sizeof *t) || !memcmp(t+1,t+2,sizeof *t))continue;
        for(unsigned k=0;k<3;k++)bytes(t+k,sizeof *t);
        bytes(gu.enabled,sizeof gu.enabled);bytes(&gu.depthmask,sizeof gu.depthmask);
        if(gu.enabled[GU_CULL_FACE])bytes(&gu.frontface,sizeof gu.frontface);
        if(gu.enabled[GU_BLEND]){bytes(&gu.op,5*sizeof(unsigned));}
        if(gu.enabled[GU_TEXTURE_2D]){bytes(&gu.texture,sizeof gu.texture);bytes(gu_uv_offset,sizeof gu_uv_offset);}
        triangles++;
    }
}
static void load(Chars *c,const char *name)
{
    memset(c,0,sizeof *c);FILE *f=fopen(name,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    c->base=malloc(n);assert(c->base && fread(c->base,1,n,f)==(size_t)n);fclose(f);
    c->h=(void *)c->base;JgcHeader *h=c->h;assert(!memcmp(h->magic,"JGC2",4));
    c->chars=(void *)(c->base+h->off_chars);c->bones=(void *)(c->base+h->off_bones);c->batch=(void *)(c->base+h->off_batches);
    c->verts=c->base+h->off_verts;c->idx=(void *)(c->base+h->off_idx);c->tex=(void *)(c->base+h->off_tex);
    c->motions=(void *)(c->base+h->off_motions);c->vert_stride=28;
}
static uint64_t run(Chars *c,unsigned ci,unsigned frame,int mode)
{
    gu_used=0;memset(&gu,0,sizeof gu);memset(gu_bones,0,sizeof gu_bones);
    memset(gum_matrices,0,sizeof gum_matrices);memset(gum_dirty,0,sizeof gum_dirty);gum_mode=GU_MODEL;gum_depth=0;
    sceGumLoadIdentity();sceGumUpdateMatrix();index_bytes=draws=slots=submitted=triangles=0;digest=UINT64_C(1469598103934665603);
    chars_frame_begin();chars_player_mesh_mode(mode);chars_player_mesh_scope(1);
    chars_recovery_flash(frame&1 ? .7f:0.f);chars_fade_begin(frame&2 ? .4f:1.f);
    chars_draw_one(c,ci,1,2,3,.37f,frame%3,frame*3.25f);
    chars_fade_end();chars_recovery_flash(0);chars_player_mesh_scope(0);chars_frame_end();return digest;
}
static void test_pulse_channels(void)
{
    const float white[3]={1,1,1};
    for(unsigned i=0;i<256;i++) {
        float edge=(float)i/255.f;
        const float strengths[]={edge,nextafterf(edge,1.f),nextafterf(edge,0.f),edge+.25f/255.f};
        for(unsigned j=0;j<4;j++)for(int damage=0;damage<2;damage++) {
            float s=strengths[j];
            if(!(s>0.f))continue;
            player_material_pulse(s,damage);
            const float offsets[3]={damage ? s:-s,-s,damage ? -s:s};
            for(unsigned v=0;v<256;v++) {
                unsigned c=0x69000000u|(v<<16)|((255-v)<<8)|v;
                assert(recovery_colour(c)==source_light_colour_offset(c,white,1,offsets));
            }
        }
    }
    chars_recovery_flash(0.f);
}
static void check_tinted_words(const unsigned *result,const unsigned *src,unsigned weights,unsigned n)
{
    unsigned head=(weights+3u)/4u,stride=head+6u;
    const float white[3]={1,1,1};
    for(unsigned i=0;i<n*stride;i++) {
        unsigned expected=i%stride==head+2 ? source_light_colour_offset(src[i],white,1.f,recovery_offset):src[i];
        assert(result[i]==expected);
    }
}
static void test_tinted_storage(void)
{
    Chars bank={0};JgcBatch batch={0};
    unsigned src[32],before[32]; /* up to four 8-word vertices */
    for(unsigned i=0;i<32;i++)src[i]=0x71030201u*(i+1);
    bank.batch=&batch;
    for(unsigned weights=4;weights<=8;weights+=4) {
        GePacket base={.bank=&bank,.batch=&batch,.nbones=20,.pages=1,.vertices=src,.count=weights,.nvert=4};
        chars_frame_begin();gu_used=0;chars_damage_flash(.25f);
        unsigned char *first=tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src);
        assert(!gu_used);
        unsigned bytes=4*((weights+3u)/4u+6u)*4u;
        check_tinted_words((const unsigned *)first,src,weights,4);
        memcpy(before,first,bytes);
        chars_recovery_flash(.5f);
        unsigned char *fallback=tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src);
        assert(gu_used && fallback!=first && !memcmp(first,before,bytes));
        check_tinted_words((const unsigned *)fallback,src,weights,4);
        chars_frame_end();chars_frame_begin();gu_used=0;
        assert(tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src)==first);
        assert(!gu_used);check_tinted_words((const unsigned *)first,src,weights,4);
        forget_packets(&bank);
        memset(ge_packet_pinned,1,sizeof ge_packet_pinned);
        fallback=tinted_packet_vertices(&bank,&batch,&base,1,4,weights,(const unsigned char *)src);
        assert(gu_used && fallback!=first);check_tinted_words((const unsigned *)fallback,src,weights,4);
        chars_frame_end();chars_recovery_flash(0);
    }
    forget_packets(&bank);
}
int main(int argc,char **argv)
{
    test_pulse_channels();test_tinted_storage();
    assert(argc==2);Chars c;load(&c,argv[1]);unsigned long old=0,new=0;unsigned cases=0;
    for(unsigned ci=0;ci<c.h->n_chars;ci++)for(unsigned f=0;f<4;f++) {
        uint64_t ref=run(&c,ci,f,0);unsigned n=triangles,original_slots=slots,original_draws=draws;old+=submitted;
        for(unsigned repeat=0;repeat<2;repeat++) {
            uint64_t got=run(&c,ci,f,1);
            if(got!=ref || triangles!=n){fprintf(stderr,"mesh mismatch model=%u frame=%u triangles=%u/%u\n",ci,f,n,triangles);abort();}
            assert(original_slots==slots && draws>=original_draws);
            if(!repeat) {
                new+=submitted;
                if(getenv("JGR_MESH_REPORT"))printf("model,%u,%s,%u,%u,%u,%u,%u,%u\n",ci,c.chars[ci].name,f,slots,submitted,draws,triangles,index_bytes);
            }
        }
        cases++;
    }
    assert(new<old);printf("player mesh checks passed cases=%u GE indices=%lu->%lu reduction=%.2f%%\n",cases,old,new,100.*(old-new)/old);
    forget_packets(&c);free(c.base);return 0;
}
