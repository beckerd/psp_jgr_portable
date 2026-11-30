#include "graffiti_glyph.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SOURCE_BASE=0x8c800000u, SAMPLES=128, MAX_VERTICES=336 };
typedef struct { int x,y; } Point;
typedef struct {
    const unsigned char *positions;
    unsigned count,polygon,end;
    float dx,dy;
} Face;

static unsigned half(const unsigned char *p){return p[0]|p[1]<<8;}
static uint32_t word(const unsigned char *p){return half(p)|(uint32_t)half(p+2)<<16;}
static float real(const unsigned char *p){float f;memcpy(&f,p,sizeof f);return f;}

static unsigned char *load_member(int japanese,unsigned member,unsigned *length)
{
    FILE *f=fopen(japanese ? "grf/font-j.afs" : "grf/font-e.afs","rb");
    if(!f)return NULL;
    unsigned char header[8],*data=NULL;
    if(fread(header,1,8,f)!=8 || memcmp(header,"AFS\0",4) || member>=word(header+4) ||
       fseek(f,8L+8L*member,SEEK_SET) || fread(header,1,8,f)!=8)goto done;
    unsigned offset=word(header),size=word(header+4);
    /* Original letter models span 21–98 KiB. Read only the chosen member. */
    if(size<76 || size>128*1024 || offset>0x7fffffffu-size || fseek(f,(long)offset,SEEK_SET))goto done;
    data=malloc(size);
    if(data && fread(data,1,size,f)!=size){free(data);data=NULL;}
    *length=size;
done:
    fclose(f);return data;
}

/* Each shape is a chain of a face mesh and its outline. Voiced kana have
 * a second pair for the accent. The original writes each 24-byte model
 * immediately before its 52-byte Ninja object. */
static int read_faces(const unsigned char *b,unsigned size,unsigned shape,Face faces[2])
{
    unsigned nodes[20],count=0;
    for(unsigned p=24;p+52<=size;p+=4){
        unsigned flags=word(b+p);
        if((flags&~17u)!=6 || word(b+p+4)!=SOURCE_BASE+p-24)continue;
        if(count==20)return -1;
        nodes[count++]=p;
    }
    if(count!=10 && count!=20)return -1;
    unsigned stride=count/5,start=shape*stride,used=0;
    float dx=0,dy=0;
    for(unsigned j=stride;j>0;j--){
        unsigned n=nodes[start+j-1],v=word(b+n-24)-SOURCE_BASE,poly=word(b+n-20)-SOURCE_BASE;
        dx+=real(b+n+8);dy+=real(b+n+12);
        if(j%2==0)continue; /* second mesh in each pair is the expanded outline */
        if(v>=size-8 || poly>=v || b[v]!=0x29 || half(b+v+4)!=0)return -1;
        unsigned num=half(b+v+6);
        if(!num || num>MAX_VERTICES || 24*num>size-v-8 || !isfinite(dx) || !isfinite(dy))return -1;
        faces[used++]=(Face){b+v+8,num,poly,v,dx,dy};
    }
    return (int)used;
}

static int edge(Point a,Point b,Point p)
{return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x);}

static void triangle(unsigned char *image,Point a,Point b,Point c)
{
    if(!edge(a,b,c))return;
    int minx=a.x,maxx=a.x,miny=a.y,maxy=a.y;
    Point extra[2]={b,c};
    for(unsigned i=0;i<2;i++){
        if(extra[i].x<minx)minx=extra[i].x;
        if(extra[i].x>maxx)maxx=extra[i].x;
        if(extra[i].y<miny)miny=extra[i].y;
        if(extra[i].y>maxy)maxy=extra[i].y;
    }
    for(int y=miny/16;y<=maxy/16;y++)for(int x=minx/16;x<=maxx/16;x++){
        Point p={16*x+8,16*y+8};int e0=edge(a,b,p),e1=edge(b,c,p),e2=edge(c,a,p);
        if((e0>=0 && e1>=0 && e2>=0)||(e0<=0 && e1<=0 && e2<=0))image[y*SAMPLES+x]=1;
    }
}

static int strips(const unsigned char *b,Face f,const Point *pts,unsigned char *image)
{
    unsigned p=f.polygon;
    while(p+2<=f.end){
        unsigned kind=b[p];
        if(kind==255)return 0;
        if(p+4>f.end)return -1;
        if(kind==8){p+=4;continue;}
        unsigned end=p+4+2*half(b+p+2);
        if(end>f.end)return -1;
        if(kind==65){
            if(end-p<6)return -1;
            unsigned n=half(b+p+4),q=p+6;
            for(unsigned s=0;s<n;s++){
                if(end-q<2)return -1;
                int len=(int16_t)half(b+q);q+=2;
                unsigned vertices=(unsigned)abs(len);
                if(vertices>(end-q)/6)return -1;
                unsigned prev=0,last=0;
                for(unsigned i=0;i<vertices;i++,q+=6){
                    unsigned index=half(b+q);
                    /* Two strips on the US disc (0 and PI) contain a stray
                     * index. Keep the rest of the strip and its winding. */
                    if(i>=2 && index<f.count && prev<f.count && last<f.count)
                        triangle(image,pts[prev],pts[last],pts[index]);
                    prev=last;last=index;
                }
            }
        }else if(kind!=17 && kind!=19)return -1;
        p=end;
    }
    return -1;
}

int graffiti_glyph_mask(int japanese,int member,unsigned shape,unsigned char pixels[4096])
{
    if(!pixels || member<0 || member>=(japanese?72:61) || shape>=5)return -1;
    unsigned size=0;
    unsigned char *b=load_member(japanese,(unsigned)member,&size);
    if(!b)return -1;
    Face faces[2];int count=read_faces(b,size,shape,faces),status=-1;
    unsigned char *samples=NULL;
    if(count<=0)goto done;
    float xmin=INFINITY,xmax=-INFINITY,ymin=INFINITY,ymax=-INFINITY;
    for(int i=0;i<count;i++)for(unsigned j=0;j<faces[i].count;j++){
        const unsigned char *p=faces[i].positions+24*j;
        float x=real(p)+faces[i].dx,y=real(p+4)+faces[i].dy;
        if(!isfinite(x)||!isfinite(y)||fabsf(x)>1000 || fabsf(y)>1000)goto done;
        xmin=fminf(xmin,x);xmax=fmaxf(xmax,x);ymin=fminf(ymin,y);ymax=fmaxf(ymax,y);
    }
    float extent=fmaxf(xmax-xmin,ymax-ymin);
    if(extent<0.001f)goto done;
    samples=calloc(SAMPLES*SAMPLES,1);
    if(!samples)goto done;
    float scale=(SAMPLES-4)/extent,cx=(xmin+xmax)*.5f,cy=(ymin+ymax)*.5f;
    for(int i=0;i<count;i++){
        Face f=faces[i];Point pts[MAX_VERTICES];
        for(unsigned j=0;j<f.count;j++){
            const unsigned char *p=f.positions+24*j;
            pts[j].x=(int)(16*(SAMPLES*.5f+(real(p)+f.dx-cx)*scale)+.5f);
            pts[j].y=(int)(16*(SAMPLES*.5f-(real(p+4)+f.dy-cy)*scale)+.5f);
            if((unsigned)pts[j].x>=16*SAMPLES || (unsigned)pts[j].y>=16*SAMPLES)goto done;
        }
        if(strips(b,f,pts,samples))goto done;
    }
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
        unsigned p=2*y*SAMPLES+2*x;
        pixels[64*y+x]=((samples[p]+samples[p+1]+samples[p+SAMPLES]+samples[p+SAMPLES+1])*255+2)/4;
    }
    status=0;
done:
    free(samples);free(b);return status;
}
