#ifndef JGR_COLLISION_SUBPATCH_H
#define JGR_COLLISION_SUBPATCH_H
/* Optional immutable bounds over consecutive source triangles. Rays already
   reject individual triangle AABBs; skipping a disjoint group is equivalent.
   Bodies must NOT use this: their authored zero-cross-product rule accepts
   infinite edge extensions outside a triangle AABB. Sphere queries also keep
   their original path. Keep every source ID/order and original narrow phase. */
#define COL_SUBPATCH_TRIANGLES 4u
#define COL_SUBPATCH_MIN_TRIANGLES 6u
#define COL_SUBPATCH_MAX_BYTES (24u*1024u)
typedef struct {
    unsigned bytes,count;
    unsigned short *first;
    float (*bounds)[6];
} ColSubpatches;
#ifndef COL_SUBPATCH_ALLOC
#define COL_SUBPATCH_ALLOC malloc
#endif
#ifndef COL_SUBPATCH_SKIPPED
#define COL_SUBPATCH_SKIPPED(n) ((void)0)
#endif
static ColSubpatches *source_subpatch_build(const Collision *c,const ColPatch *patches,unsigned count)
{
#ifdef JGR_NO_SOURCE_SUBPATCH
    (void)c;(void)patches;(void)count;return NULL;
#else
    unsigned index_bytes=(count*sizeof(unsigned short)+3u)&~3u;
    if(index_bytes+sizeof(ColSubpatches)>=COL_SUBPATCH_MAX_BYTES)return NULL;
    unsigned limit=(COL_SUBPATCH_MAX_BYTES-index_bytes-sizeof(ColSubpatches))/(6*sizeof(float)),n=0;
    for(unsigned i=0;i<count;i++)if(patches[i].count>=COL_SUBPATCH_MIN_TRIANGLES) {
        unsigned add=(patches[i].count+COL_SUBPATCH_TRIANGLES-1)/COL_SUBPATCH_TRIANGLES;
        if(add>limit-n)return NULL;n+=add;
    }
    size_t bytes=sizeof(ColSubpatches)+index_bytes+(size_t)n*6*sizeof(float);
    if(!n || n>=65535 || bytes>COL_SUBPATCH_MAX_BYTES)return NULL;
    ColSubpatches *s=COL_SUBPATCH_ALLOC(bytes);if(!s)return NULL;
    s->bytes=(unsigned)bytes;s->count=n;s->first=(unsigned short *)(s+1);
    s->bounds=(float (*)[6])((unsigned char *)s->first+index_bytes);
    n=0;
    for(unsigned i=0;i<count;i++) {
        const ColPatch *p=patches+i;s->first[i]=65535;
        if(p->count<COL_SUBPATCH_MIN_TRIANGLES)continue;
        s->first[i]=(unsigned short)n;
        for(unsigned j=0;j<p->count;j+=COL_SUBPATCH_TRIANGLES) {
            float *box=s->bounds[n++];
            for(int k=0;k<3;k++){box[k]=INFINITY;box[k+3]=-INFINITY;}
            unsigned end=j+COL_SUBPATCH_TRIANGLES;if(end>p->count)end=p->count;
            for(unsigned t=j;t<end;t++) {
                const ColTri *tri=static_triangle(c,p->first+t);
                for(int v=0;v<3;v++)for(int k=0;k<3;k++) {
                    float x=tri->v[v*3+k];if(x<box[k])box[k]=x;if(x>box[k+3])box[k+3]=x;
                }
            }
        }
    }
    return s;
#endif
}
static int source_subpatch_outside(const float box[6],const float low[3],const float high[3])
{
    for(int k=0;k<3;k++)if(box[k+3]<low[k] || box[k]>high[k])return 1;
    return 0;
}
#endif
