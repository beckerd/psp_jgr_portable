#include <assert.h>
#include <stdio.h>
#include "render_capture.h"
enum { PIXELS=512*272, BYTES=PIXELS*4 };
static uint16_t source16[PIXELS];
static unsigned char expected[BYTES],saved[BYTES],scratch[JGR_CAPTURE_CHUNK_BYTES];
static unsigned used,calls,maximum,partial;
static int failure;
static int writer(int fd,const void *data,unsigned bytes)
{
    assert(fd==7 && bytes<=JGR_CAPTURE_CHUNK_BYTES);calls++;
    if(failure==1)return -99;
    if(failure==2)return 0;
    if(failure==3)return (int)bytes+1;
    if(bytes>maximum)maximum=bytes;
    if(partial && bytes>partial)bytes=partial;
    assert(used+bytes<=BYTES);memcpy(saved+used,data,bytes);used+=bytes;return bytes;
}
int main(void)
{
    for(unsigned i=0;i<PIXELS;i++) {
        source16[i]=(uint16_t)i;
        unsigned p=source16[i],r=p&31,g=(p>>5)&63,b=p>>11;
        expected[i*4]=(r<<3)|(r>>2);expected[i*4+1]=(g<<2)|(g>>4);
        expected[i*4+2]=(b<<3)|(b>>2);expected[i*4+3]=255;
    }
    for(unsigned format=0;format<=3;format+=3)for(unsigned split=0;split<2;split++) {
        used=calls=maximum=0;partial=split ? 47:0;
        const void *source=format ? (const void *)expected:(const void *)source16;
        assert(jgr_capture_frame_write(7,source,PIXELS,format,scratch,sizeof scratch,writer)==BYTES);
        assert(used==BYTES && maximum<=sizeof scratch && calls>=BYTES/sizeof scratch);
        assert(!memcmp(saved,expected,BYTES));
    }
    used=0;partial=3;
    assert(jgr_capture_frame_write(7,source16,31,0,scratch,7,writer)==124);
    assert(used==124 && !memcmp(saved,expected,124));
    for(failure=1;failure<=3;failure++)for(int format=0;format<=3;format+=3) {
        used=0;
        assert(jgr_capture_frame_write(7,format ? (void *)expected:(void *)source16,8,format,scratch,sizeof scratch,writer)==(failure==1 ? -99:failure==2 ? -2:-3));
        assert(!used);
    }
    failure=0;
    assert(jgr_capture_frame_write(7,source16,PIXELS,1,scratch,sizeof scratch,writer)==-4);
    assert(jgr_capture_frame_write(7,source16,PIXELS,0,scratch,3,writer)==-1);
    assert(jgr_capture_frame_write(7,NULL,PIXELS,0,scratch,sizeof scratch,writer)==-1);
    puts("frame capture conversion and write-failure checks passed");
}
