/* Setup-only colour-preserving RGBA quantization. Keep <=256 distinct colours
 * exactly; otherwise split a full-precision, weighted histogram and remap to
 * its nearest palette entries. No coarse RGB buckets, dithering or gameplay
 * work. Transparent/opaque endpoints and the renderer's alpha-test boundary
 * stay in separate boxes. Integer arithmetic and total sort orders are shared
 * by CPU and ME; storage is bounded by the validated image pixel count. */
typedef struct {uint32_t rgba,count,index;} DetailColor;
typedef struct {unsigned first,count,axis;uint64_t score;} DetailBox;
static uint32_t detail_pixel(const unsigned char *p)
{return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static unsigned detail_class(uint32_t rgba)
{unsigned a=rgba>>24;return !a?0:a<=32?1:a<255?2:3;}
static unsigned detail_channel(uint32_t rgba,unsigned axis)
{
    unsigned a=rgba>>24;
    /* Premultiplied RGB measures visible colour, not invisible edge RGB.
     * Extra alpha weight protects translucency as well as colour detail. */
    return axis==3?2*a:((((rgba>>(axis*8))&255)*a+127)/255);
}
static int detail_rgba_order(const void *a,const void *b)
{uint32_t x=((const DetailColor *)a)->rgba,y=((const DetailColor *)b)->rgba;return x<y?-1:x>y;}
static int detail_axis_order(const void *a,const void *b,unsigned axis)
{unsigned x=detail_channel(((const DetailColor *)a)->rgba,axis),y=detail_channel(((const DetailColor *)b)->rgba,axis);return x<y?-1:x>y?1:detail_rgba_order(a,b);}
static int detail_r_order(const void *a,const void *b){return detail_axis_order(a,b,0);}
static int detail_g_order(const void *a,const void *b){return detail_axis_order(a,b,1);}
static int detail_b_order(const void *a,const void *b){return detail_axis_order(a,b,2);}
static int detail_a_order(const void *a,const void *b){return detail_axis_order(a,b,3);}
static void detail_box(DetailBox *box,const DetailColor *colors,unsigned first,unsigned count)
{
    unsigned low[4]={510,510,510,510},high[4]={0},pixels=0;
    for(unsigned i=first;i<first+count;i++) {
        pixels+=colors[i].count;
        for(unsigned k=0;k<4;k++){unsigned c=detail_channel(colors[i].rgba,k);if(c<low[k])low[k]=c;if(c>high[k])high[k]=c;}
    }
    unsigned axis=0;for(unsigned k=1;k<4;k++)if(high[k]-low[k]>high[axis]-low[axis])axis=k;
    unsigned range=high[axis]-low[axis];
    *box=(DetailBox){first,count,axis,count>1?(uint64_t)pixels*range*range:0};
}
static int detail_quantize(const unsigned char *image,unsigned n,Pixel **palette_out,uint32_t **indices_out)
{
    if(!n || n>1024u*1024u)return 0;
    DetailColor *colors=malloc((size_t)n*sizeof *colors);DetailBox *boxes=malloc(256*sizeof *boxes);
    Pixel *palette=calloc(256,sizeof *palette);uint32_t *indices=malloc((size_t)n*sizeof *indices);int ok=0;
    if(!colors || !boxes || !palette || !indices)goto done;
    for(unsigned i=0;i<n;i++)colors[i]=(DetailColor){detail_pixel(image+i*4),1,0};
    indexed_sort(colors,n,sizeof *colors,detail_rgba_order);
    unsigned unique=0;
    for(unsigned i=0;i<n;i++) {
        if(unique && colors[unique-1].rgba==colors[i].rgba)colors[unique-1].count++;
        else colors[unique++]=colors[i];
    }
    unsigned count=0;
    if(unique<=256) {
        for(unsigned i=0;i<unique;i++){palette[i].v=colors[i].rgba;colors[i].index=i;}
        count=unique;
    } else {
        for(unsigned first=0;first<unique;) {
            unsigned end=first+1,group=detail_class(colors[first].rgba);
            while(end<unique && detail_class(colors[end].rgba)==group)end++;
            detail_box(boxes+count++,colors,first,end-first);first=end;
        }
        while(count<256) {
            unsigned chosen=0;for(unsigned i=1;i<count;i++)if(boxes[i].score>boxes[chosen].score)chosen=i;
            DetailBox box=boxes[chosen];if(!box.score)break;
            IndexedCompare *compare=box.axis==0?detail_r_order:box.axis==1?detail_g_order:box.axis==2?detail_b_order:detail_a_order;
            indexed_sort(colors+box.first,box.count,sizeof *colors,compare);
            unsigned total=0,weight=0,split=0;
            for(unsigned i=0;i<box.count;i++)total+=colors[box.first+i].count;
            while(split<box.count-1){weight+=colors[box.first+split++].count;if(weight>=(total+1)/2)break;}
            detail_box(boxes+chosen,colors,box.first,split);
            detail_box(boxes+count++,colors,box.first+split,box.count-split);
        }
        for(unsigned b=0;b<count;b++) {
            const DetailBox *box=boxes+b;uint64_t sum[3]={0},alpha=0;unsigned total=0;
            for(unsigned i=box->first;i<box->first+box->count;i++) {
                unsigned a=colors[i].rgba>>24;uint64_t weight=(uint64_t)a*colors[i].count;
                total+=colors[i].count;alpha+=weight;
                for(unsigned k=0;k<3;k++)sum[k]+=((colors[i].rgba>>(8*k))&255)*weight;
            }
            if(alpha) {
                palette[b].c.r=(unsigned char)((sum[0]+alpha/2)/alpha);
                palette[b].c.g=(unsigned char)((sum[1]+alpha/2)/alpha);
                palette[b].c.b=(unsigned char)((sum[2]+alpha/2)/alpha);
                palette[b].c.a=(unsigned char)((alpha+total/2)/total);
            }else palette[b].v=colors[box->first].rgba;
        }
        unsigned channels[256][4],groups[256];
        for(unsigned j=0;j<count;j++) {
            groups[j]=detail_class(palette[j].v);
            for(unsigned k=0;k<4;k++)channels[j][k]=detail_channel(palette[j].v,k);
        }
        for(unsigned i=0;i<unique;i++) {
            unsigned best=0,error=~0u,group=detail_class(colors[i].rgba),value[4];
            for(unsigned k=0;k<4;k++)value[k]=detail_channel(colors[i].rgba,k);
            for(unsigned j=0;j<count;j++)if(groups[j]==group) {
                unsigned e=0;for(unsigned k=0;k<4;k++){int d=(int)value[k]-(int)channels[j][k];e+=(unsigned)(d*d);}
                if(e<error){best=j;error=e;if(!e)break;}
            }
            colors[i].index=best;
        }
        indexed_sort(colors,unique,sizeof *colors,detail_rgba_order);
    }
    for(unsigned i=0;i<n;i++) {
        uint32_t rgba=detail_pixel(image+i*4);unsigned low=0,high=unique;
        while(low<high){unsigned mid=low+(high-low)/2;if(colors[mid].rgba<rgba)low=mid+1;else high=mid;}
        if(low==unique || colors[low].rgba!=rgba)goto done;
        indices[i]=colors[low].index;
    }
    *palette_out=palette;*indices_out=indices;palette=NULL;indices=NULL;ok=1;
done:free(colors);free(boxes);free(palette);free(indices);return ok;
}
