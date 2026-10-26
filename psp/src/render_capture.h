#ifndef JGR_RENDER_CAPTURE_H
#define JGR_RENDER_CAPTURE_H
#include <string.h>
#include <stdint.h>

/* Memory-stick drivers receive bounded ordinary-RAM buffers, never EDRAM.
   The caller owns fixed scratch storage; no heap or frame-sized stack copy. */
#define JGR_CAPTURE_CHUNK_BYTES 4096u
typedef int (*JgrCaptureWriter)(int,const void *,unsigned);
static int jgr_capture_send(int fd,const void *data,unsigned bytes,JgrCaptureWriter writer)
{
    unsigned sent=0;
    while(sent<bytes) {
        int written=writer(fd,(const unsigned char *)data+sent,bytes-sent);
        if(written<0)return written;
        if(!written)return -2;
        if((unsigned)written>bytes-sent)return -3;
        sent+=(unsigned)written;
    }
    return (int)sent;
}
static int jgr_capture_write(int fd,const void *source,unsigned bytes,
                            void *scratch,unsigned capacity,JgrCaptureWriter writer)
{
    if(!source || !scratch || !capacity || !writer || bytes>0x7fffffffu)return -1;
    if(capacity>JGR_CAPTURE_CHUNK_BYTES)capacity=JGR_CAPTURE_CHUNK_BYTES;
    const unsigned char *pixels=source;
    unsigned done=0;
    while(done<bytes) {
        unsigned count=bytes-done;if(count>capacity)count=capacity;
        memcpy(scratch,pixels+done,count);
        int result=jgr_capture_send(fd,scratch,count,writer);
        if(result<0)return result;
        done+=count;
    }
    return (int)done;
}
/* PSP display formats: 0=5650, 3=8888. Always save canonical RGBA8888,
   converting after measurement in the same bounded ordinary-RAM buffer. */
static int jgr_capture_frame_write(int fd,const void *source,unsigned pixels,int format,
                                   void *scratch,unsigned capacity,JgrCaptureWriter writer)
{
    if(!source || !scratch || !writer || capacity<4 || pixels>0x1fffffffu)return -1;
    if(format==3)return jgr_capture_write(fd,source,pixels*4u,scratch,capacity,writer);
    if(format!=0)return -4;
    if(capacity>JGR_CAPTURE_CHUNK_BYTES)capacity=JGR_CAPTURE_CHUNK_BYTES;
    unsigned done=0;
    while(done<pixels) {
        unsigned count=pixels-done;if(count>capacity/4)count=capacity/4;
        unsigned char *out=scratch;
        for(unsigned i=0;i<count;i++) {
            uint16_t p;memcpy(&p,(const unsigned char *)source+(done+i)*2u,2);
            unsigned r=p&31u,g=(p>>5)&63u,b=p>>11;
            out[i*4]=(r<<3)|(r>>2);out[i*4+1]=(g<<2)|(g>>4);
            out[i*4+2]=(b<<3)|(b>>2);out[i*4+3]=255;
        }
        int result=jgr_capture_send(fd,scratch,count*4u,writer);
        if(result<0)return result;
        done+=count;
    }
    return (int)(done*4u);
}
#endif
