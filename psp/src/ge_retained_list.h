#ifndef JGR_GE_RETAINED_LIST_H
#define JGR_GE_RETAINED_LIST_H
#include <stdint.h>
#include <string.h>
/* Copy a completed, straight-line city command span into persistent storage.
   GetMemory inserts forward BASE/JUMP pairs around inline vertices/indices.
   Skip those data islands while relocating addresses into the copied span.
   External resident meshes/material CALLs stay external. Unknown control
   flow, shared relocation BASEs and references to other transient frame
   allocations fail closed. The caller owns/fences both memory lifetimes. */
static unsigned ge_retained_copy(unsigned *out,unsigned capacity,const unsigned *in,unsigned bytes,
                                uintptr_t destination,uintptr_t source,uintptr_t frame,unsigned frame_bytes)
{
    const uintptr_t address_mask=0x0fffffffu;
    destination&=address_mask;source&=address_mask;frame&=address_mask;
    if(!bytes || (bytes&3u) || bytes>capacity || capacity-bytes<4 ||
       (source&15u)!=(destination&15u) || source+bytes>frame+frame_bytes || source<frame)return 0;
    memcpy(out,in,bytes);
    unsigned base=0,output_base=0,known=0,words=bytes/4;
    for(unsigned at=0;at<words;) {
        unsigned word=in[at],command=word>>24;
        if(command==0x10){output_base=base=(word&0x000f0000u)<<8;known=1;}
        else if(command==0x01 || command==0x02 || command==0x08 || command==0x0a) {
            if(!known)return 0;
            uintptr_t address=base|(word&0x00ffffffu);
            int internal=address>=source && address<source+bytes;
            if(command==0x08 && address==source+bytes)internal=1;
            if(internal) {
                if(command==0x0a || !at || in[at-1]>>24!=0x10)return 0;
                uintptr_t moved=destination+(address-source);
                out[at-1]=0x10000000u|((moved>>8)&0x000f0000u);
                out[at]=(word&0xff000000u)|(moved&0x00ffffffu);
                output_base=(unsigned)moved&0x0f000000u;
            } else if((address>=frame && address<frame+frame_bytes) || output_base!=base)return 0;
            if(command==0x08) {
                if(!internal || (address&3u) || address<=source+at*4)return 0;
                at=(unsigned)(address-source)/4;continue;
            }
        } else if(command==0x09 || command==0x0b || command==0x0c || command==0x0e || command==0x0f || command==0x13) {
            return 0; /* BJUMP, RET, END, SIGNAL, FINISH, OFFSETADDR */
        }
        at++;
    }
    out[words]=0x0b000000u;
    return bytes+4;
}
#endif
