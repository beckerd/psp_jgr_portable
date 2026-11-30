#include "../../src/graffiti_jpeg.h"
#include "../../src/graffiti_library.h"
#include "../../src/graffiti_texture_size.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __PSP__
#include <pspiofilemgr.h>
extern void *jgr_picture_memory(void *old,size_t n);
#else
#include <stdio.h>
static void *jgr_picture_memory(void *old,size_t n)
{if(!n){free(old);return NULL;}return old ? realloc(old,n):calloc(1,n);}
#endif

#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MALLOC(n) jgr_picture_memory(NULL,n)
#define STBI_REALLOC(p,n) jgr_picture_memory(p,n)
#define STBI_FREE(p) ((void)jgr_picture_memory(p,0))
#define STB_IMAGE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include <stb_image.h>
#pragma GCC diagnostic pop

typedef struct {
#ifdef __PSP__
    SceUID fd;
#else
    FILE *file;
#endif
    int used,valid,end;
    unsigned char buffer[8192];
} Reader;

static int seek_reader(Reader *r,int offset,int origin)
{
    r->valid=r->used=r->end=0;
#ifdef __PSP__
    return sceIoLseek(r->fd,offset,origin)<0 ? -1:0;
#else
    return fseek(r->file,offset,origin);
#endif
}
static int read_bytes(void *user,char *dst,int bytes)
{
    Reader *r=user;int count=0;
    while(count<bytes){
        if(r->used==r->valid){
#ifdef __PSP__
            int got=sceIoRead(r->fd,r->buffer,sizeof r->buffer);
#else
            int got=(int)fread(r->buffer,1,sizeof r->buffer,r->file);
#endif
            if(got<=0){r->end=1;break;}
            r->valid=got;r->used=0;
        }
        int n=r->valid-r->used;
        if(n>bytes-count)n=bytes-count;
        memcpy(dst+count,r->buffer+r->used,n);
        r->used+=n;count+=n;
    }
    return count;
}
static void skip_bytes(void *user,int n)
{
    Reader *r=user;
    int after=r->used+n;
    if(after>=0 && after<=r->valid){r->used=after;return;}
    if(seek_reader(r,n-(r->valid-r->used),1))r->end=1;
}
static int at_end(void *user){return ((Reader *)user)->end;}
static stbi_io_callbacks callbacks={read_bytes,skip_bytes,at_end};

/* stb keeps the JPEG's native component planes until entropy decoding
   finishes. Upsample only rows used by the tag (and row zero for its erase
   key), using stb's normal chroma filter. This avoids a second full RGB image. */
static const unsigned char *component_row(stbi__jpeg *j,unsigned c,unsigned y)
{
    unsigned hs=j->img_h_max/j->img_comp[c].h,vs=j->img_v_max/j->img_comp[c].v;
    unsigned phase=y+vs/2,lower=phase/vs,h=j->img_comp[c].y;
    unsigned previous=lower ? lower-1:0;
    if(lower>=h)lower=h-1;
    if(previous>=h)previous=h-1;
    unsigned char *a=j->img_comp[c].data+previous*j->img_comp[c].w2;
    unsigned char *b=j->img_comp[c].data+lower*j->img_comp[c].w2;
    if(phase%vs<vs/2){unsigned char *t=a;a=b;b=t;}
    unsigned char *line=j->img_comp[c].linebuf;
    /* stb passes line1 as "near" during the second half of the phase. */
    if(hs==1 && vs==1)return b;
    unsigned lo=(j->s->img_x+hs-1)/hs;
    if(hs==1 && vs==2)return stbi__resample_row_v_2(line,b,a,lo,hs);
    if(hs==2 && vs==1)return stbi__resample_row_h_2(line,b,a,lo,hs);
    if(hs==2 && vs==2)return stbi__resample_row_hv_2(line,b,a,lo,hs);
    return stbi__resample_row_generic(line,b,a,lo,hs);
}
static void sample_row(stbi__jpeg *j,unsigned y,unsigned char *rgb)
{
    const unsigned char *a=component_row(j,0,y);
    unsigned w=j->s->img_x;
    if(j->s->img_n==1){
        for(unsigned x=0;x<w;x++)memset(rgb+x*3,a[x],3);
        return;
    }
    const unsigned char *b=component_row(j,1,y),*c=component_row(j,2,y);
    if(j->rgb==3 || (!j->jfif && j->app14_color_transform==0)){
        for(unsigned x=0;x<w;x++){rgb[x*3]=a[x];rgb[x*3+1]=b[x];rgb[x*3+2]=c[x];}
    }else stbi__YCbCr_to_RGB_row(rgb,a,b,c,w,3);
}
/* stb allocates full component planes in MCU blocks, including the padded
   right/bottom edges. Progressive JPEG keeps a second 16-bit coefficient
   plane per component. Both survive while our sampled rows are built. */
static uint64_t scratch_required(const stbi__jpeg *j)
{
    unsigned w=j->s->img_x,h=j->s->img_y;
    int hm=1,vm=1;
    for(int i=0;i<j->s->img_n;i++){
        if(j->img_comp[i].h>hm)hm=j->img_comp[i].h;
        if(j->img_comp[i].v>vm)vm=j->img_comp[i].v;
    }
    uint64_t columns=(w+8*hm-1)/(8*hm),rows=(h+8*vm-1)/(8*vm);
    uint64_t required=sizeof *j+3u*w+1u+2u*JGR_JPEG_ALLOC_OVERHEAD;
    for(int i=0;i<j->s->img_n;i++){
        uint64_t plane=columns*rows*64*j->img_comp[i].h*j->img_comp[i].v;
        required+=plane+15+JGR_JPEG_ALLOC_OVERHEAD;  /* aligned component */
        required+=w+3+JGR_JPEG_ALLOC_OVERHEAD;       /* chroma resampling */
        if(j->progressive)required+=2*plane+15+JGR_JPEG_ALLOC_OVERHEAD;
    }
    return required;
}
static int decode(Reader *r,unsigned size,unsigned short *pixels,unsigned char *dist,
                  size_t scratch_budget)
{
    unsigned char end[2];
    if(seek_reader(r,-2,2) || read_bytes(r,(char *)end,2)!=2 ||
       end[0]!=255 || end[1]!=217 || seek_reader(r,0,0))return -1;
    if(scratch_budget<sizeof(stbi__jpeg)+JGR_JPEG_ALLOC_OVERHEAD)return GRAFFITI_ART_TOO_LARGE;
    stbi__jpeg *j=STBI_MALLOC(sizeof *j);
    if(!j)return -1;
    stbi__context io={0};
    memset(j,0,sizeof *j);
    j->s=&io;
    stbi__setup_jpeg(j);
    stbi__start_callbacks(&io,&callbacks,r);
    unsigned char *rgb=NULL;
    int result=-1;
    if(!stbi__decode_jpeg_header(j,STBI__SCAN_header))goto done;
    unsigned sw=io.img_x,sh=io.img_y;
    /* Progressive scans retain coefficients as well as the byte planes. */
    if((io.img_n!=1 && io.img_n!=3) || !sw || !sh)goto done;
    if((uint64_t)sw*sh>(j->progressive?2u:8u)*1024*1024 ||
       scratch_required(j)>scratch_budget){
        result=GRAFFITI_ART_TOO_LARGE;
        goto done;
    }
    if(seek_reader(r,0,0))goto done;
    memset(j,0,sizeof *j);j->s=&io;stbi__setup_jpeg(j);
    stbi__start_callbacks(&io,&callbacks,r);
    if(!stbi__decode_jpeg_image(j) || !j->scan_n)goto done;
    rgb=STBI_MALLOC(sw*3+1);if(!rgb)goto done;
    for(int c=0;c<io.img_n;c++){
        j->img_comp[c].linebuf=STBI_MALLOC(sw+3);
        if(!j->img_comp[c].linebuf)goto done;
    }
    unsigned w=graffiti_texture_width(size),h=128,original_w=128u<<size;
    unsigned box_w=sw<original_w ? sw:original_w,box_h=sh<h ? sh:h;
    unsigned left=(original_w-box_w)/2,top=(h-box_h)/2;
    memset(pixels,0,w*h*sizeof *pixels);memset(dist,0,w*h);
    sample_row(j,0,rgb);
    unsigned char key[3];memcpy(key,rgb,3);
    for(unsigned dy=0;dy<box_h;dy++){
        unsigned sy=(2*dy+1)*sh/(2*box_h);
        if(sy)sample_row(j,sy,rgb);
        for(unsigned dx=0;dx<w;dx++){
            unsigned logical=(2*dx+1)*original_w/(2*w);
            if(logical<left || logical>=left+box_w)continue;
            unsigned sx=(2*(logical-left)+1)*sw/(2*box_w);
            const unsigned char *p=rgb+sx*3;
            unsigned pos=(dy+top)*w+dx;
            pixels[pos]=0xf000u|(p[0]>>4)|(p[1]&0xf0u)|((p[2]&0xf0u)<<4);
            int difference=0;
            for(unsigned c=0;c<3;c++){
                int v=abs((int)p[c]-key[c]);if(v>difference)difference=v;
            }
            dist[pos]=(unsigned char)difference;
        }
    }
    result=0;
done:
    STBI_FREE(rgb);stbi__cleanup_jpeg(j);STBI_FREE(j);
    return result;
}
int jgr_picture_decode(const char *path,unsigned size,unsigned short *pixels,unsigned char *dist,
                       size_t scratch_budget)
{
    Reader r={0};
#ifdef __PSP__
    r.fd=sceIoOpen(path,PSP_O_RDONLY,0);if(r.fd<0)return -1;
#else
    r.file=fopen(path,"rb");if(!r.file)return -1;
#endif
    int result=decode(&r,size,pixels,dist,scratch_budget);
#ifdef __PSP__
    sceIoClose(r.fd);
#else
    fclose(r.file);
#endif
    return result;
}
#ifndef __PSP__
int graffiti_jpeg_read(const char *path,unsigned size,unsigned short *pixels,unsigned char *dist)
{return jgr_picture_decode(path,size,pixels,dist,SIZE_MAX);}
#endif
