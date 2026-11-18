#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <assert.h>
#include <pspkernel.h>
#include "list2d.h"

static const unsigned char *input;
static size_t input_size,position,chunk,stop;
static SceOff reported_size;
static int open_error,seek_error,read_error,descriptors,allocations,alloc_calls,alloc_fail;
static int test_open(const char *path,int flags,int mode)
{(void)path;(void)flags;(void)mode;if(open_error)return -1;descriptors++;position=0;return 7;}
static SceOff test_seek(SceUID fd,SceOff offset,int origin)
{assert(fd==7);(void)offset;if(seek_error==origin+1)return -1;if(origin==PSP_SEEK_END)return reported_size;position=0;return 0;}
static int test_read(SceUID fd,void *data,unsigned size)
{
    assert(fd==7);
    if(position>=stop)return read_error ? -1:0;
    size_t n=size;if(n>chunk)n=chunk;if(n>input_size-position)n=input_size-position;if(n>stop-position)n=stop-position;
    memcpy(data,input+position,n);position+=n;return (int)n;
}
static int test_close(SceUID fd){assert(fd==7);assert(descriptors==1);descriptors--;return 0;}
static void *test_malloc(size_t n)
{if(++alloc_calls==alloc_fail)return NULL;void *p=malloc(n);if(p)allocations++;return p;}
static void *test_calloc(size_t n,size_t size)
{if(++alloc_calls==alloc_fail)return NULL;void *p=calloc(n,size);if(p)allocations++;return p;}
static void test_free(void *p){if(p){assert(allocations>0);allocations--;}free(p);}
#undef sceIoOpen
#undef sceIoLseek
#undef sceIoRead
#undef sceIoClose
#define sceIoOpen test_open
#define sceIoLseek test_seek
#define sceIoRead test_read
#define sceIoClose test_close
#define malloc test_malloc
#define calloc test_calloc
#define free test_free
#include "../src/list2d.c"
#undef malloc
#undef calloc
#undef free

static float sampled_uv[4];
void tex2d_batch_begin(void){}
void tex2d_batch_end(void){}
void tex2d_draw_entry(const Tex2d *t,float x,float y,float w,float h,float pu,float pv,unsigned argb,float u0,float v0,float u1,float v1)
{(void)t;(void)x;(void)y;(void)w;(void)h;(void)pu;(void)pv;(void)argb;sampled_uv[0]=u0;sampled_uv[1]=v0;sampled_uv[2]=u1;sampled_uv[3]=v1;}

static void check_reflections(void)
{
    unsigned char entry[64]={0};
    const float uv[4]={.25f,.375f,.75f,.875f};memcpy(entry+0x30,uv,sizeof uv);
    Tex2dSet tex={.n=1};List2d list={.n=1,.sx=1,.sy=1,.e=entry};List2dSet lists={.n=1,.l=&list};
    for(unsigned flags=0;flags<=24;flags+=8) {
        entry[2]=(unsigned char)flags;
        list2d_draw(&lists,0,&tex,0,0);
        assert(sampled_uv[0]==uv[flags&16 ? 2:0] && sampled_uv[2]==uv[flags&16 ? 0:2]);
        assert(sampled_uv[1]==uv[flags&8 ? 3:1] && sampled_uv[3]==uv[flags&8 ? 1:3]);
    }
}

static void configure(const unsigned char *data,size_t size)
{
    assert(!allocations && !descriptors);
    input=data;input_size=size;reported_size=(SceOff)size;position=0;chunk=stop=SIZE_MAX;
    open_error=seek_error=read_error=alloc_calls=alloc_fail=0;
}
static void run(int valid)
{
    List2dSet s;memset(&s,0xa5,sizeof s);
    int result=list2d_load(&s,"fixture");assert(!descriptors);
    if(!valid){assert(result<0);assert(!s.n && !s.l && !s.data);assert(!allocations);}
    else {
        assert(!result && s.data && !memcmp(s.data,input,input_size));
        assert(s.n==rd32(input+4));size_t offset=8;
        for(unsigned i=0;i<s.n;i++) {
            const unsigned char *p=input+offset;List2d *l=s.l+i;
            assert(l->n==rd32(p) && l->rot==(int)rd32(p+16));
            assert(!memcmp(&l->x,p+4,4) && !memcmp(&l->y,p+8,4) && !memcmp(&l->z,p+12,4));
            assert(!memcmp(&l->sx,p+20,4) && !memcmp(&l->sy,p+24,4));
            assert(l->e==s.data+offset+28);offset+=28+(size_t)l->n*64;
        }
        assert(offset==input_size);
    }
    list2d_free(&s);list2d_free(&s);assert(!s.n && !s.l && !s.data && !allocations);
}
static void word(unsigned char *p,unsigned value){memcpy(p,&value,4);}
static unsigned char *file_bytes(const char *path,size_t *size)
{
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>=8);rewind(f);
    unsigned char *b=malloc((size_t)n);assert(b);assert(fread(b,1,(size_t)n,f)==(size_t)n);assert(!fclose(f));*size=(size_t)n;return b;
}
int main(int argc,char **argv)
{
    unsigned char good[8+28+64+28+128]={0},bad[sizeof good+1];
    memcpy(good,"L2D1",4);word(good+4,2);word(good+8,1);word(good+100,2);
    for(size_t i=12;i<36;i++)good[i]=(unsigned char)i;
    configure(good,sizeof good);run(1);
    for(size_t n=0;n<sizeof good;n++){configure(good,n);run(0);}
    memcpy(bad,good,sizeof good);bad[sizeof good]=0;configure(bad,sizeof bad);run(0);
    memcpy(bad,good,sizeof good);bad[0]='X';configure(bad,sizeof good);run(0);
    for(unsigned i=0;i<3;i++){
        memcpy(bad,good,sizeof good);word(bad+(i==0 ? 4:i==1 ? 8:100),UINT_MAX);configure(bad,sizeof good);run(0);
    }
    for(int fail=1;fail<=2;fail++){configure(good,sizeof good);alloc_fail=fail;run(0);}
    configure(good,sizeof good);open_error=1;run(0);
    configure(good,sizeof good);seek_error=PSP_SEEK_END+1;run(0);
    configure(good,sizeof good);seek_error=PSP_SEEK_SET+1;run(0);
    configure(good,sizeof good);reported_size=(SceOff)INT_MAX+1;run(0);assert(!alloc_calls);
    for(unsigned n=1;n<=17;n++){configure(good,sizeof good);chunk=n;run(1);}
    for(unsigned n=0;n<sizeof good;n++)for(int error=0;error<2;error++){
        configure(good,sizeof good);chunk=7;stop=n;read_error=error;run(0);
    }
    memcpy(bad,"L2D1",4);word(bad+4,0);configure(bad,8);run(1);
    for(int i=1;i<argc;i++){
        size_t n;unsigned char *b=file_bytes(argv[i],&n);
        configure(b,n);run(1);configure(b,n);chunk=13;run(1);
        printf("valid asset %s: %u lists, %zu bytes\n",argv[i],rd32(b+4),n);free(b);
    }
    check_reflections();
    puts("list2d bounds, short reads, allocation failures and ownership checks passed");return 0;
}
