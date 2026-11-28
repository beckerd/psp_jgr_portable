/* JGM3 prepares authored levels up to the GE's eight image slots. The base image
 * keeps its exact decoded colours. Reuse its palette colours, then spend
 * spare entries on authored mip colours with the largest weighted error.
 * Alpha must match exactly; RGB retains the existing 12/255 RMSE ceiling
 * independently at EVERY level. A chain that cannot meet it uses RGBA8888.
 * This is preparation work only, never animation or frame-loop work. */
typedef struct {uint32_t rgba;unsigned count,error,index;} MipFullColor;
static int mip_full_compare(const void *a,const void *b)
{uint32_t x=*(const uint32_t *)a,y=*(const uint32_t *)b;return x<y ? -1:x>y;}
static unsigned mip_full_distance(uint32_t a,uint32_t b)
{
    if((a>>24)!=(b>>24))return 1000000;
    unsigned n=0;for(unsigned c=0;c<3;c++){int d=(int)((a>>(c*8))&255)-(int)((b>>(c*8))&255);n+=(unsigned)(d*d);}return n;
}
static unsigned mip_full_nearest(uint32_t color,const uint32_t *palette,unsigned count,unsigned *error)
{
    unsigned best=1000000,index=0;
    for(unsigned j=0;j<count;j++){
        unsigned e=mip_full_distance(color,palette[j]);
        if(e<best){best=e;index=j;if(!e)break;}
    }
    *error=best;return index;
}
static unsigned mip_full_at(unsigned x,unsigned y,unsigned stride,unsigned bytes)
{unsigned bx=x*bytes;return (y/8)*stride*bytes*8+(bx/16)*128+(y%8)*16+bx%16;}
static unsigned mip_full_levels(unsigned width)
{
    unsigned levels=0;
    while(width>1 && levels<7){width/=2;levels++;}
    return levels;
}
static int mip_full_lower(const unsigned char *raw,const MipSource *s,const unsigned char *base,MipTexture *t)
{
    MIP_COUNT(lower_candidates);
    unsigned levels=mip_full_levels(t->width),total=0,upper=0;
    for(unsigned l=1;l<=levels;l++){
        unsigned w=t->width>>l;total+=w*w;
        if(w>=8)upper=total;
    }
    uint32_t *rgba=malloc(total*4),*sorted=malloc(total*4);MipFullColor *colors=calloc(upper,sizeof *colors);
    unsigned char *encoded=NULL;int result=-1;unsigned at=0;
    if(!rgba || !sorted || !colors)goto done;
    /* Full authored levels in DMA-aligned twiddled PVRTs follow four extra
       padding bytes. Keep the legacy base fingerprint decoder unchanged. */
    unsigned pad=s->df==0x12 ? 4:0;
    if(s->bytes<pad)goto done;
    for(unsigned l=1;l<=levels;l++) {
        unsigned w=t->width>>l;unsigned char *p=mip_decode(raw+pad,s->bytes-pad,s->pf,s->df,s->width,w);
        if(!p)goto done;
        for(unsigned j=0;j<w*w;j++)rgba[at++]=der_word(p+j*4);
        free(p);
    }
    /* Freeze the existing 8x8-and-larger palette before adding far colours.
       A distant texel must never change the colour seen at a closer distance. */
    memcpy(sorted,rgba,upper*4);qsort(sorted,upper,4,mip_full_compare);
    unsigned count=0;for(unsigned j=0;j<upper;j++) {
        if(!count || colors[count-1].rgba!=sorted[j])colors[count++].rgba=sorted[j];
        colors[count-1].count++;
    }
    uint32_t palette[256];unsigned np=0;unsigned char used[256]={0},map[256]={0};
    for(unsigned j=0;j<t->width*t->height;j++)used[base[1024+j]]=1;
    for(unsigned j=0;j<256;j++)if(used[j]) {
        uint32_t c=der_word(base+j*4);unsigned k=0;while(k<np && palette[k]!=c)k++;
        if(k==np)palette[np++]=c;
        map[j]=(unsigned char)k;
    }
    for(unsigned j=0;j<count;j++)colors[j].index=mip_full_nearest(colors[j].rgba,palette,np,&colors[j].error);
    while(np<256) {
        unsigned best=0;uint64_t score=0;
        for(unsigned j=0;j<count;j++){uint64_t n=(uint64_t)colors[j].count*colors[j].error;if(n>score){best=j;score=n;}}
        if(!score)break;
        palette[np]=colors[best].rgba;
        for(unsigned j=0;j<count;j++){unsigned e=mip_full_distance(colors[j].rgba,palette[np]);if(e<colors[j].error){colors[j].error=e;colors[j].index=np;}}
        np++;
    }
    /* The histogram already has the final nearest entry and error for each
     * colour. Reuse the sorting buffer for per-pixel indices during encoding. */
    uint32_t *indices=sorted;
    unsigned direct=0;at=0;
    for(unsigned w=t->width/2;w>=8;w/=2) {
        uint64_t error=0;
        for(unsigned j=0;j<w*w;j++) {
            uint32_t color=rgba[at];
            unsigned lo=0,hi=count;
            while(lo<hi){
                unsigned mid=lo+(hi-lo)/2;
                if(colors[mid].rgba<color)lo=mid+1;else hi=mid;
            }
            const MipFullColor *match=&colors[lo];
            indices[at++]=match->index;
            if((palette[match->index]>>24)!=(color>>24))direct=1;
            error+=match->error;
        }
        if(error>144ull*w*w*3)direct=1;
    }
    unsigned upper_direct=direct;
    for(unsigned w=4;at<total;w/=2) {
        uint64_t error=0;
        for(unsigned j=0;j<w*w;j++){
            uint32_t color=rgba[at];unsigned distance;
            unsigned index=mip_full_nearest(color,palette,np,&distance);
            if(distance && np<256){index=np++;palette[index]=color;distance=0;}
            indices[at++]=index;
            if((palette[index]>>24)!=(color>>24))direct=1;
            error+=distance;
        }
        if(error>144ull*w*w*3)direct=1;
    }
    StageTextureLayout layout={direct ? 0:(unsigned short)((np+7)/8*32),direct ? 2:0,(unsigned char)levels,t->fnv};
    unsigned bytes=stage_texture_storage(&layout,t->width,t->height);encoded=calloc(1,bytes);if(!encoded)goto done;
    if(!direct)for(unsigned j=0;j<np;j++)der_encode(encoded+j*4,palette[j]);
    unsigned offset=layout.palette_bytes,bpp=direct ? 4:1;
    /* The base is already swizzled T8; remapping indices does not change RGBA. */
    for(unsigned y=0;y<t->height;y++)for(unsigned x=0;x<t->width;x++) {
        unsigned index=base[1024+mip_full_at(x,y,t->width,1)],dst=offset+mip_full_at(x,y,t->width,bpp);
        if(direct)memcpy(encoded+dst,base+index*4,4);else encoded[dst]=map[index];
    }
    offset+=stage_texture_image_bytes(t->width,t->height,layout.packed4);at=0;
    for(unsigned l=1;l<=levels;l++) {
        unsigned w=t->width>>l,stride=stage_texture_stride(w,layout.packed4);
        for(unsigned y=0;y<w;y++)for(unsigned x=0;x<w;x++) {
            unsigned dst=offset+mip_full_at(x,y,stride,bpp);
            if(direct)der_encode(encoded+dst,at<upper && !upper_direct ? palette[indices[at]]:rgba[at]);
            else encoded[dst]=(unsigned char)indices[at];
            at++;
        }
        offset+=stage_texture_image_bytes(w,w,layout.packed4);
    }
    if(t->matched) {
        if(t->cost!=bytes || memcmp(&t->layout,&layout,sizeof layout) || memcmp(t->lower,encoded,bytes))t->ambiguous=1;
    }else {t->matched=t->quality=1;t->layout=layout;t->cost=bytes;t->lower=encoded;encoded=NULL;}
    result=0;
done:free(encoded);free(rgba);free(sorted);free(colors);return result;
}
/* PSP-specific far-window images have no authored PVR chain. Filter their
 * prepared opaque pixels on the host/setup path, retaining the exact base
 * and its palette. Runtime uses the ordinary immutable JGM3 sampler. */
static int mip_generated_lower(Derived *d,MipTexture *t)
{
    unsigned width=t->width,bytes=1024+width*width,levels=0;
    unsigned char *base=malloc(bytes),*linear=malloc(width*width*4);int result=-1;
    if(!base||!linear)goto done;
    if(der_read(d,t->clut,base,1024)||der_read(d,t->pixels,base+1024,bytes-1024))goto done;
    uint32_t palette[256];for(unsigned i=0;i<256;i++)palette[i]=der_word(base+i*4);
    for(unsigned y=0;y<width;y++)for(unsigned x=0;x<width;x++){
        unsigned index=base[1024+mip_full_at(x,y,width,1)];
        if((palette[index]>>24)!=255)goto done;
        memcpy(linear+4*(y*width+x),base+index*4,4);
    }
    for(unsigned w=width/2;w>=8;w/=2)levels++;
    t->layout=(StageTextureLayout){1024,0,(unsigned char)levels,t->fnv};
    t->cost=stage_texture_storage(&t->layout,width,width);t->lower=calloc(1,t->cost);if(!t->lower)goto done;
    memcpy(t->lower,base,bytes);unsigned offset=bytes;
    for(unsigned l=1;l<=levels;l++){
        unsigned w=width/2,stride=stage_texture_stride(w,0);
        for(unsigned y=0;y<w;y++)for(unsigned x=0;x<w;x++){
            uint32_t color=0xff000000u;
            for(unsigned c=0;c<3;c++){
                unsigned value=0;
                for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++)value+=linear[4*((y*2+j)*width+x*2+i)+c];
                color|=((value+2)/4)<<(c*8);
            }
            unsigned error,index=mip_full_nearest(color,palette,256,&error);
            t->lower[offset+mip_full_at(x,y,stride,1)]=(unsigned char)index;
            /* In-place compaction is safe: all four inputs precede writes
             * to their next source row. Keep full precision between levels. */
            der_encode(linear+4*(y*w+x),color);
        }
        offset+=stage_texture_image_bytes(w,w,0);width=w;
    }
    t->matched=t->quality=1;result=0;
done:free(base);free(linear);return result;
}
