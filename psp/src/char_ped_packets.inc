/* Ninja retains owner-transformed vertices and consumes strips (2956e0 /
   293c54). Keep our existing GE palettes/material packets, but share exact
   weighted records inside each packet and reconstruct ordered strips.
   This cold path runs only while building an immutable packet. */
#include "char_strip.h"
#define PED_PACKET_MAX_VERTICES 256u
static int compact_ped_packet(unsigned char *vertices,unsigned stride,
    unsigned short *indices,unsigned *nvert,unsigned *nidx)
{
    if(!*nvert || *nvert>PED_PACKET_MAX_VERTICES || !*nidx ||
       *nidx>CHAR_STRIP_MAX_INDICES || *nidx%3)return 0;
    for(unsigned i=0;i<*nidx;i++)if(indices[i]>=*nvert)return 0;
    unsigned short remap[PED_PACKET_MAX_VERTICES],strip[CHAR_STRIP_MAX_INDICES];
    unsigned unique=0;
    for(unsigned i=0;i<*nvert;i++) {
        const unsigned char *src=vertices+i*stride;unsigned j=0;
        /* Compare bytes, including palette weights, UV, colour and XYZ.
           Equal positions with distinct seams or owners remain distinct. */
        while(j<unique && memcmp(vertices+j*stride,src,stride))j++;
        if(j==unique){if(j!=i)memcpy(vertices+j*stride,src,stride);unique++;}
        remap[i]=(unsigned short)j;
    }
    for(unsigned i=0;i<*nidx;i++)indices[i]=remap[indices[i]];
    *nvert=unique;
    unsigned count=char_strip_indices(strip,*nidx,indices,*nidx);
    if(!count)return 0; /* Unique records still work with triangle indices. */
    memcpy(indices,strip,count*sizeof *strip);*nidx=count;return 1;
}

/* Encode each natural run in the source triangle order. Short runs share
   an indexed triangle-list command. Descriptors follow the aligned index
   bytes and specify the actual GE primitive and count for each run. */
static unsigned char_packet_runs(unsigned char *dst,const unsigned short *idx,unsigned count,
                                 unsigned width,unsigned capacity,unsigned *packed_count)
{
    if(count<6 || count%3 || count>CHAR_STRIP_MAX_INDICES)return 0;
    unsigned short packed[CHAR_STRIP_MAX_INDICES];unsigned commands[CHAR_STRIP_MAX_INDICES/3];
    unsigned used=0,ncommands=0,list=0;
    for(unsigned i=0;i<count;) {
        unsigned end=i+3;
        unsigned short a=idx[i+1],b=idx[i+2];
        if(idx[i]!=a && idx[i]!=b && a!=b)while(end<count) {
            const unsigned short *t=idx+end;unsigned odd=((end-i)/3)&1;
            if(t[0]!=(odd ? b:a) || t[1]!=(odd ? a:b) || a==t[2] || b==t[2])break;
            a=b;b=t[2];end+=3;
        }
        unsigned triangles=(end-i)/3;
        if(triangles<3) {
            memcpy(packed+used,idx+i,6);used+=3;i+=3;list+=3;continue;
        }
        if(list){commands[ncommands++]=0x04030000u|list;list=0;}
        commands[ncommands++]=0x04040000u|(triangles+2u);
        packed[used++]=idx[i];packed[used++]=idx[i+1];
        for(;i<end;i+=3)packed[used++]=idx[i+2];
    }
    if(list)commands[ncommands++]=0x04030000u|list;
    unsigned offset=(used*width+3u)&~3u,bytes=offset+4u*(4u+ncommands);
    if(used>=count || bytes>capacity)return 0;
    if(width==1)for(unsigned i=0;i<used;i++)dst[i]=(unsigned char)packed[i];
    else memcpy(dst,packed,used*2u);
    GeIndexRuns *meta=(void *)(dst+offset);meta->count=ncommands;
    uintptr_t address=(uintptr_t)dst;
    meta->index_base=0x10000000u|((address>>8)&0x000f0000u);
    meta->index_address=0x02000000u|(address&0x00ffffffu);
    memcpy(meta->primitives,commands,ncommands*4u);meta->primitives[ncommands]=0x0b000000u;
    *packed_count=used;
    return bytes;
}
/* No command refers to a packet until its construction finishes. Return
   unused trailing pages before publication; all live packets stay pinned. */
static void trim_ped_packet(unsigned page,unsigned *pages,unsigned bytes)
{
    if(!*pages)return;
    unsigned needed=(bytes+255)/256;
    for(unsigned i=needed;i<*pages;i++) {
        ge_packet_pinned[page+i]=0;ge_packet_owner[page+i]=0;
    }
    *pages=needed;
}
