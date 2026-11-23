/* Setup-only weighted median-cut quantization shared by the CPU and ME.
 * All splits and nearest-colour ties use integer arithmetic. */
typedef struct {uint32_t rgba,count;} DetailColor;
typedef struct {unsigned first,axis,pixels;uint64_t score;} DetailBox;
#define DETAIL_END UINT32_MAX

static uint32_t detail_pixel(const unsigned char *p)
{return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static unsigned detail_class(uint32_t rgba)
{unsigned a=rgba>>24;return !a?0:a<=32?1:a<255?2:3;}
static unsigned detail_channel(uint32_t rgba,unsigned axis)
{
    unsigned a=rgba>>24;
    return axis==3?2*a:((((rgba>>(axis*8))&255)*a+127)/255);
}

/* Sort pixel positions by packed RGBA with four stable byte passes. Keep the
 * inverse map for swizzling: each source pixel gets its histogram row here. */
static unsigned detail_histogram(const unsigned char *image,unsigned n,DetailColor *colors,
                                 uint32_t *order,uint32_t *indices)
{
    uint32_t *src=order,*dst=indices;
    for(unsigned i=0;i<n;i++)order[i]=i;
    for(unsigned channel=0;channel<4;channel++){
        unsigned bins[256]={0};
        for(unsigned i=0;i<n;i++)bins[image[4*i+channel]]++;
        if(bins[image[channel]]==n)continue;
        unsigned start=0;
        for(unsigned j=0;j<256;j++){unsigned count=bins[j];bins[j]=start;start+=count;}
        for(unsigned i=0;i<n;i++){
            unsigned pixel=src[i];
            dst[bins[image[4*pixel+channel]]++]=pixel;
        }
        uint32_t *swap=src;src=dst;dst=swap;
    }
    if(src!=order)memcpy(order,src,n*sizeof *order);
    unsigned unique=0;
    for(unsigned i=0;i<n;i++){
        unsigned pixel=order[i];uint32_t rgba=detail_pixel(image+4*pixel);
        if(!unique || colors[unique-1].rgba!=rgba)colors[unique++]=(DetailColor){rgba,0};
        colors[unique-1].count++;
        indices[pixel]=unique-1;
    }
    return unique;
}

static DetailBox detail_box(const DetailColor *colors,const uint32_t *next,unsigned first)
{
    unsigned low[4]={510,510,510,510},high[4]={0},pixels=0;
    for(unsigned i=first;i!=DETAIL_END;i=next[i]){
        pixels+=colors[i].count;
        for(unsigned k=0;k<4;k++){
            unsigned c=detail_channel(colors[i].rgba,k);
            if(c<low[k])low[k]=c;
            if(c>high[k])high[k]=c;
        }
    }
    unsigned axis=0;
    for(unsigned k=1;k<4;k++)if(high[k]-low[k]>high[axis]-low[axis])axis=k;
    unsigned range=high[axis]-low[axis];
    return (DetailBox){first,axis,pixels,(uint64_t)pixels*range*range};
}

/* Each box's list stays in ascending RGBA order. A channel histogram locates
 * the weighted median; within its bin, RGBA order gives the exact tie break.
 * The greatest (channel, RGBA) entry always stays in the right box. */
static unsigned detail_bin(uint32_t rgba,unsigned axis)
{return axis==3?rgba>>24:detail_channel(rgba,axis);}
static void detail_split(const DetailColor *colors,uint32_t *next,DetailBox *left,DetailBox *right)
{
    unsigned bins[256]={0},max_bin=0,last=left->first,axis=left->axis;
    for(unsigned i=left->first;i!=DETAIL_END;i=next[i]){
        unsigned bin=detail_bin(colors[i].rgba,axis);
        bins[bin]+=colors[i].count;
        if(bin>=max_bin){max_bin=bin;last=i;}
    }
    unsigned median=0,remaining=(left->pixels+1)/2;
    while(bins[median]<remaining)remaining-=bins[median++];
    uint32_t heads[2],*tail[2]={&heads[0],&heads[1]};
    for(unsigned i=left->first;i!=DETAIL_END;){
        unsigned following=next[i],bin=detail_bin(colors[i].rgba,axis);
        int lower=i!=last && (bin<median || (bin==median && remaining));
        if(lower && bin==median)remaining-=colors[i].count<remaining?colors[i].count:remaining;
        unsigned side=lower?0:1;
        *tail[side]=i;tail[side]=&next[i];
        i=following;
    }
    *tail[0]=*tail[1]=DETAIL_END;
    *left=detail_box(colors,next,heads[0]);
    *right=detail_box(colors,next,heads[1]);
}

static unsigned detail_distance(const uint16_t a[4],const uint16_t b[4])
{
    int r=(int)a[0]-b[0],g=(int)a[1]-b[1],blue=(int)a[2]-b[2],alpha=(int)a[3]-b[3];
    return (unsigned)(r*r+g*g+blue*blue+alpha*alpha);
}

/* The box's own palette entry gives an upper bound. On any single channel
 * a squared difference greater than that bound rules out the whole colour.
 * Order the candidates by the widest channel in this alpha class. */
static void detail_map_group(const DetailColor *colors,unsigned first,unsigned end,uint32_t *map,
                             const Pixel *palette,unsigned count,const uint16_t channels[256][4])
{
    unsigned group=detail_class(colors[first].rgba),low[4]={510,510,510,510},high[4]={0};
    unsigned char members[256],sorted[256];unsigned members_count=0;
    for(unsigned j=0;j<count;j++)if(detail_class(palette[j].v)==group){
        members[members_count++]=(unsigned char)j;
        for(unsigned k=0;k<4;k++){
            unsigned v=channels[j][k];if(v<low[k])low[k]=v;if(v>high[k])high[k]=v;
        }
    }
    unsigned axis=0;
    for(unsigned k=1;k<4;k++)if(high[k]-low[k]>high[axis]-low[axis])axis=k;
    unsigned shift=axis==3,starts[256]={0};
    for(unsigned k=0;k<members_count;k++)starts[channels[members[k]][axis]>>shift]++;
    for(unsigned k=1;k<256;k++)starts[k]+=starts[k-1];
    for(unsigned k=members_count;k>0;k--){
        unsigned j=members[k-1];
        sorted[--starts[channels[j][axis]>>shift]]=(unsigned char)j;
    }
    for(unsigned i=first;i<end;i++){
        uint16_t value[4];
        for(unsigned k=0;k<4;k++)value[k]=(uint16_t)detail_channel(colors[i].rgba,k);
        unsigned best=map[i],error=detail_distance(value,channels[best]);
        unsigned at=starts[value[axis]>>shift];
        while(at){
            int delta=(int)value[axis]-channels[sorted[at-1]][axis];
            if((unsigned)(delta*delta)>error)break;
            at--;
        }
        for(;at<members_count;at++){
            unsigned j=sorted[at];
            int delta=(int)channels[j][axis]-value[axis];
            if(delta>0 && (unsigned)(delta*delta)>error)break;
            unsigned e=detail_distance(value,channels[j]);
            /* Equal coordinates occur in ascending palette order. */
            if(!e){best=j;break;}
            if(e<error || (e==error && j<best)){best=j;error=e;}
        }
        map[i]=best;
    }
}

static int detail_quantize(const unsigned char *image,unsigned n,Pixel **palette_out,uint32_t **indices_out)
{
    if(!n || n>1024u*1024u)return 0;
    DetailColor *colors=malloc((size_t)n*sizeof *colors);
    uint32_t *order=malloc((size_t)n*sizeof *order),*indices=malloc((size_t)n*sizeof *indices);
    DetailBox *boxes=malloc(256*sizeof *boxes);Pixel *palette=calloc(256,sizeof *palette);int ok=0;
    if(!colors || !order || !indices || !boxes || !palette)goto done;
    unsigned unique=detail_histogram(image,n,colors,order,indices);
    if(unique<=256){
        for(unsigned i=0;i<unique;i++)palette[i].v=colors[i].rgba;
    }else{
        unsigned count=0;
        for(unsigned i=0;i<unique;i++)order[i]=i+1;
        for(unsigned first=0;first<unique;){
            unsigned end=first+1,group=detail_class(colors[first].rgba);
            while(end<unique && detail_class(colors[end].rgba)==group)end++;
            order[end-1]=DETAIL_END;
            boxes[count++]=detail_box(colors,order,first);
            first=end;
        }
        while(count<256){
            unsigned chosen=0;
            for(unsigned i=1;i<count;i++)if(boxes[i].score>boxes[chosen].score)chosen=i;
            if(!boxes[chosen].score)break;
            detail_split(colors,order,&boxes[chosen],&boxes[count++]);
        }
        for(unsigned b=0;b<count;b++){
            const DetailBox *box=boxes+b;uint64_t sum[3]={0},alpha=0;
            for(unsigned i=box->first;i!=DETAIL_END;){
                unsigned following=order[i];
                uint64_t weight=(uint64_t)(colors[i].rgba>>24)*colors[i].count;
                alpha+=weight;
                for(unsigned k=0;k<3;k++)sum[k]+=((colors[i].rgba>>(8*k))&255)*weight;
                order[i]=b;i=following;
            }
            if(alpha){
                palette[b].c.r=(unsigned char)((sum[0]+alpha/2)/alpha);
                palette[b].c.g=(unsigned char)((sum[1]+alpha/2)/alpha);
                palette[b].c.b=(unsigned char)((sum[2]+alpha/2)/alpha);
                palette[b].c.a=(unsigned char)((alpha+box->pixels/2)/box->pixels);
            }else palette[b].v=colors[box->first].rgba;
        }
        uint16_t channels[256][4];
        for(unsigned j=0;j<count;j++)for(unsigned k=0;k<4;k++)
            channels[j][k]=(uint16_t)detail_channel(palette[j].v,k);
        for(unsigned first=0;first<unique;){
            unsigned end=first+1,group=detail_class(colors[first].rgba);
            while(end<unique && detail_class(colors[end].rgba)==group)end++;
            detail_map_group(colors,first,end,order,palette,count,channels);
            first=end;
        }
        for(unsigned i=0;i<n;i++)indices[i]=order[indices[i]];
    }
    *palette_out=palette;*indices_out=indices;palette=NULL;indices=NULL;ok=1;
done:
    free(colors);free(order);free(indices);free(boxes);free(palette);return ok;
}
