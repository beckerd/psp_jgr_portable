#ifndef JGR_STAGE_TEXTURE_PACK_H
#define JGR_STAGE_TEXTURE_PACK_H
#include <string.h>
/* JGM2/3's eight-byte per-texture storage plan. Images retain every decoded
   colour: T4 is admitted only when base and authored mips use <=16 indices.
   T8 keeps its original indices; palettes contain their complete used prefix. */
typedef struct {
    unsigned short palette_bytes;
    unsigned char packed4,levels; /* 0=T8, 1=T4, 2=RGBA8888 (JGM3). */
    unsigned base_key;
} StageTextureLayout;
static inline unsigned stage_texture_stride(unsigned w,int packed4)
{unsigned minimum=packed4==1 ? 32:packed4==2 ? 4:16;return w<minimum ? minimum:w;}
/* Even the 1x1 level occupies a complete 16-byte by 8-row swizzle tile. */
static inline unsigned stage_texture_image_bytes(unsigned w,unsigned h,int packed4)
{return stage_texture_stride(w,packed4)*(h<8 ? 8:h)*(packed4==2 ? 4:1)/(packed4==1 ? 2:1);}
static inline unsigned stage_texture_storage(const StageTextureLayout *p,unsigned w,unsigned h)
{
    unsigned n=p->palette_bytes;
    for(unsigned l=0;l<=p->levels;l++)n+=stage_texture_image_bytes(w>>l,h>>l,p->packed4);
    return n;
}
static inline StageTextureLayout stage_texture_plan(const unsigned char *base,unsigned pixels,
    const unsigned char *lower,unsigned lower_bytes,int force_t8)
{
    unsigned char used[256]={0};unsigned count=0,maximum=0;
    for(unsigned i=0;i<pixels;i++)used[base[1024+i]]=1;
    for(unsigned i=0;i<lower_bytes;i++)used[lower[i]]=1;
    for(unsigned i=0;i<256;i++)if(used[i]){count++;maximum=i;}
    StageTextureLayout p={0};p.packed4=!force_t8 && count<=16;p.levels=lower_bytes ? 2:0;
    p.palette_bytes=p.packed4 ? 64:(maximum/8+1)*32;
    return p;
}
static inline void stage_texture_pack(unsigned char *out,const StageTextureLayout *p,
    unsigned w,unsigned h,const unsigned char *base,const unsigned char *lower)
{
    unsigned char used[256]={0},map[256]={0};unsigned pixels=w*h;
    if(p->packed4) {
        for(unsigned i=0;i<pixels;i++)used[base[1024+i]]=1;
        if(p->levels)for(unsigned i=0;i<pixels/4+pixels/16;i++)used[lower[i]]=1;
        memset(out,0,p->palette_bytes);unsigned n=0;
        for(unsigned i=0;i<256;i++)if(used[i]){map[i]=(unsigned char)n;memcpy(out+4*n++,base+4*i,4);}
    }else memcpy(out,base,p->palette_bytes);
    out+=p->palette_bytes;const unsigned char *in=base+1024;
    for(unsigned l=0;l<=p->levels;l++) {
        unsigned bytes=stage_texture_image_bytes(w,h,p->packed4);
        if(!p->packed4)memcpy(out,in,bytes);
        else {
            /* T8 blocks cover 16 pixels; T4 blocks cover 32. Repack logical
               rows, not adjacent blocks, and pad narrow levels to one block. */
            unsigned row=stage_texture_stride(w,1)/2;memset(out,0,bytes);
            for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++) {
                unsigned src=(y/8)*w*8+(x/16)*128+(y%8)*16+x%16;
                unsigned dst=(y/8)*row*8+(x/32)*128+(y%8)*16+(x%32)/2;
                out[dst]|=(unsigned char)(map[in[src]]<<((x&1)*4));
            }
        }
        out+=bytes;in=l ? in+w*h:lower;w>>=1;h>>=1;
    }
}
#endif
