#ifndef JGR_CHAR_STRIP_H
#define JGR_CHAR_STRIP_H

#define CHAR_STRIP_MAX_INDICES 1024u

/* A packet uses one GE command. Only a continuous strip can save index
   traffic without adding triangles to that command. Verify the entire
   ordered list (including winding and the last vertex) before writing. */
static unsigned char_strip_indices(unsigned short *out,unsigned capacity,
                                  const unsigned short *idx,unsigned count)
{
    if(!out || !idx || count<6 || count>CHAR_STRIP_MAX_INDICES || count%3)return 0;
    unsigned triangles=count/3,needed=triangles+2;
    if(needed>capacity)return 0;
    unsigned short a=idx[0],b=idx[1];
    for(unsigned i=0;i<triangles;i++) {
        const unsigned short *t=idx+3*i;
        if(t[0]!=(i&1 ? b:a) || t[1]!=(i&1 ? a:b) ||
           a==b || a==t[2] || b==t[2])return 0;
        a=b;b=t[2];
    }
    out[0]=idx[0];out[1]=idx[1];
    for(unsigned i=0;i<triangles;i++)out[i+2]=idx[i*3+2];
    return needed;
}

#endif
