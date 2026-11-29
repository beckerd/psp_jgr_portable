#ifndef JGR_INDEXED_ART_MIPS_H
#define JGR_INDEXED_ART_MIPS_H

#include <stdint.h>
#include <string.h>

/* Stage-load workspace. Average premultiplied colors so transparent artwork
   cannot tint adjacent letters. GE mip levels share the base image's CLUT.
   A small nearest-color tree and an exact-result cache keep large pages
   from needing a 256-color search for each output texel. */
#define INDEXED_ART_CACHE 2048u
typedef struct {
    uint32_t rb[256],ga[256],cache_color[INDEXED_ART_CACHE];
    unsigned short cache_entry[INDEXED_ART_CACHE]; /* palette index + 1 */
    unsigned char color[256][4],order[256],axis[256];
    unsigned count;
} IndexedArtPalette;

static void indexed_art_tree(IndexedArtPalette *m,unsigned lo,unsigned hi)
{
    if(hi-lo<=1)return;
    int low[4]={255,255,255,255},high[4]={0};
    for(unsigned i=lo;i<hi;i++){
        const unsigned char *c=m->color[m->order[i]];
        for(unsigned k=0;k<4;k++){
            if(c[k]<low[k])low[k]=c[k];
            if(c[k]>high[k])high[k]=c[k];
        }
    }
    unsigned axis=0;
    int spread=0;
    for(unsigned k=0;k<4;k++){
        int width=(high[k]-low[k])*(k==3 ? 2:1);
        if(width>spread){spread=width;axis=k;}
    }
    for(unsigned i=lo+1;i<hi;i++){
        unsigned j=i,entry=m->order[i],key=m->color[entry][axis];
        while(j>lo && m->color[m->order[j-1]][axis]>key){
            m->order[j]=m->order[j-1];j--;
        }
        m->order[j]=(unsigned char)entry;
    }
    unsigned mid=(lo+hi)/2;
    m->axis[mid]=(unsigned char)axis;
    indexed_art_tree(m,lo,mid);
    indexed_art_tree(m,mid+1,hi);
}

static inline void indexed_art_palette(IndexedArtPalette *m,const unsigned char *rgba,unsigned count)
{
    m->count=count;
    memset(m->cache_entry,0,sizeof m->cache_entry);
    for(unsigned i=0;i<count;i++,rgba+=4){
        unsigned char *c=m->color[i];
        for(unsigned k=0;k<3;k++)c[k]=(rgba[k]*rgba[3]+127u)/255u;
        c[3]=rgba[3];m->order[i]=(unsigned char)i;
        m->rb[i]=c[0]|((unsigned)c[2]<<16);
        m->ga[i]=c[1]|((unsigned)c[3]<<16);
    }
    indexed_art_tree(m,0,count);
}

static void indexed_art_nearest(const IndexedArtPalette *m,unsigned lo,unsigned hi,
                                const int q[4],int *error,unsigned *best)
{
    if(lo==hi)return;
    unsigned mid=(lo+hi)/2,entry=m->order[mid];
    const unsigned char *c=m->color[entry];
    int d[4]={q[0]-c[0],q[1]-c[1],q[2]-c[2],q[3]-c[3]};
    int e=d[0]*d[0]+d[1]*d[1]+d[2]*d[2]+4*d[3]*d[3];
    if(e<*error){*error=e;*best=entry;}
    if(!*error || hi-lo==1)return;
    unsigned axis=m->axis[mid];
    int delta=d[axis]*(axis==3 ? 2:1);
    if(delta<0){
        indexed_art_nearest(m,lo,mid,q,error,best);
        if(delta*delta<*error)indexed_art_nearest(m,mid+1,hi,q,error,best);
    }else{
        indexed_art_nearest(m,mid+1,hi,q,error,best);
        if(delta*delta<*error)indexed_art_nearest(m,lo,mid,q,error,best);
    }
}

static inline unsigned indexed_art_average(IndexedArtPalette *m,unsigned a,unsigned b,unsigned c,unsigned d)
{
    if(a==b && a==c && a==d)return a;
    /* Two independent 16-bit lanes per sum. Each lane fits 4*255+2. */
    unsigned rb=((m->rb[a]+m->rb[b]+m->rb[c]+m->rb[d]+0x20002u)>>2)&0xff00ffu;
    unsigned ga=((m->ga[a]+m->ga[b]+m->ga[c]+m->ga[d]+0x20002u)>>2)&0xff00ffu;
    uint32_t key=rb|(ga<<8);
    unsigned slot=((key^(key>>16))*2654435761u)>>21;
    if(m->cache_entry[slot] && m->cache_color[slot]==key)return m->cache_entry[slot]-1;
    const int q[4]={(int)(rb&255u),(int)(ga&255u),(int)(rb>>16),(int)(ga>>16)};
    unsigned best=a;
    int error=8*255*255;
    indexed_art_nearest(m,0,m->count,q,&error,&best);
    m->cache_color[slot]=key;m->cache_entry[slot]=(unsigned short)(best+1);
    return best;
}

/* Every selected ad is a square T8 image. A GE tile is 16x8 pixels. */
static inline unsigned indexed_art_offset(unsigned x,unsigned y,unsigned stride)
{return (y>>3)*stride*8u+(x>>4)*128u+(y&7u)*16u+(x&15u);}

static inline void indexed_art_half(IndexedArtPalette *m,const unsigned char *src,
                                    unsigned char *dst,unsigned width)
{
    unsigned half=width/2,stride=width<16 ? 16:width,out_stride=half<16 ? 16:half;
    if(half<16)memset(dst,0,out_stride*((half+7u)&~7u));
    for(unsigned y=0;y<half;y++)for(unsigned x=0;x<half;x++){
        const unsigned char *p=src+indexed_art_offset(2*x,2*y,stride);
        dst[indexed_art_offset(x,y,out_stride)]=(unsigned char)indexed_art_average(m,p[0],p[1],p[16],p[17]);
    }
}
#endif
