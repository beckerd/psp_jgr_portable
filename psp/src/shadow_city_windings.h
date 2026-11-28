#ifndef JGR_SHADOW_CITY_WINDINGS_H
#define JGR_SHADOW_CITY_WINDINGS_H
#include <math.h>
#include <stdint.h>
#include <string.h>

/* Classify only a small, shared city caster. Uncertain faces are sent to
   both original GE winding passes. The packed sections are CW, uncertain,
   CCW and fully offscreen. Reordering within one stencil operation commutes
   even at saturation. A moved camera can still use every original face. */
#define SHADOW_WINDING_LIMIT 256u
typedef struct {
    unsigned short front,back_first,back,valid;
    float projection[4];
} ShadowCityWindings;
typedef struct {float x,y,error;unsigned outside;} ShadowScreenPoint;
typedef struct {
    ShadowScreenPoint point[SHADOW_WINDING_LIMIT];
    unsigned char mask[SHADOW_WINDING_LIMIT];
    unsigned low,high,count,point_at,face_at,classes[4];
    float m[12],lens[2],depth[2],bound,translation;
    int moved;
    const float *held_lens;
} ShadowWindingJob;
static inline float shadow_ge_value(float v)
{
    uint32_t bits;memcpy(&bits,&v,4);bits&=0xffffff00u;memcpy(&v,&bits,4);return v;
}
/* A retained volume is in its capture camera's coordinates. Bound one
   coordinate of its motion by |translation| + max(|R-I|) * sum(|v|).
   The classification includes a further unit and 0.1% of the position
   magnitude for matrix arithmetic and the GE's screen-coordinate rounding. */
#define SHADOW_SCREEN_ROTATION .05f
#define SHADOW_SCREEN_TRANSLATION 16.f
static inline unsigned shadow_edge_code(float x,float y,float w,float hx,float hy)
{
    return (x < -w-hx)|((x > w+hx)<<1)|( (y < -w-hy)<<2)|((y > w+hy)<<3);
}
/* Four low bits use one quarter of the ordinary camera-motion bound. A
   common bit on three corners proves the whole triangle is outside. */
static inline unsigned shadow_screen_tiers(const float v[3],const float lens[2])
{
    float size=fabsf(v[0])+fabsf(v[1])+fabsf(v[2]);
    float x=lens[0]*v[0],y=lens[1]*v[1],w=-v[2];
    float fixed=1.f+.001f*size,motion=SHADOW_SCREEN_TRANSLATION+SHADOW_SCREEN_ROTATION*size;
    float error=fixed+.25f*motion;
    unsigned near=shadow_edge_code(x,y,w,(lens[0]+1.f)*error,(lens[1]+1.f)*error);
    if(!near)return 0;
    error=fixed+motion;
    return near|(shadow_edge_code(x,y,w,(lens[0]+1.f)*error,(lens[1]+1.f)*error)<<4);
}
static inline unsigned shadow_screen_replay_tier(const float captured[2],const float lens[4],const float view[16])
{
    if(!(captured[0]>0 && captured[0]==lens[0] && captured[1]==lens[1]))return 0;
    /* The fixed allowance above includes GE rounding for this range of
       translations, including cancellation within an individual edge. */
    for(unsigned r=0;r<3;r++)if(!(fabsf(shadow_ge_value(view[4*r+3]))<=256.f))return 0;
    unsigned tier=2;
    /* A vertex outside a screen edge has capture-camera edge distance
       -z +/- focal * axis. Bound the change of that expression directly
       under the GE's float24 replay matrix. Forward camera travel can
       tighten both side planes without bringing an excluded face back. */
    for(unsigned axis=0;axis<2;axis++) {
        float focal=lens[axis],weight=focal+1.f;
        float translation=focal*fabsf(shadow_ge_value(view[axis*4+3]))-shadow_ge_value(view[11]);
        if(!(translation<=weight*SHADOW_SCREEN_TRANSLATION))return 0;
        if(translation>weight*(SHADOW_SCREEN_TRANSLATION*.25f))tier=1;
        for(unsigned k=0;k<3;k++) {
            float side=shadow_ge_value(view[axis*4+k])-(float)(axis==k);
            float depth=shadow_ge_value(view[8+k])-(float)(k==2);
            float rotation=focal*fabsf(side)+fabsf(depth);
            if(!(rotation<=weight*SHADOW_SCREEN_ROTATION))return 0;
            if(rotation>weight*(SHADOW_SCREEN_ROTATION*.25f))tier=1;
        }
    }
    return tier;
}
static inline int shadow_winding_projection(float lens[4],const float *p)
{
    if(!p || !(p[0]>0 && p[5]>0 && p[14]==-1 &&
       p[1]==0 && p[2]==0 && p[3]==0 && p[4]==0 && p[6]==0 && p[7]==0 &&
       p[8]==0 && p[9]==0 && p[12]==0 && p[13]==0 && p[15]==0))return 0;
    lens[0]=shadow_ge_value(p[0]);lens[1]=shadow_ge_value(p[5]);
    lens[2]=shadow_ge_value(p[10]);lens[3]=shadow_ge_value(p[11]);return 1;
}
static inline int shadow_winding_begin(ShadowWindingJob *j,const uint16_t *ix,unsigned n,
                                       const float projection[4],const float *view)
{
    if(!n || n>3*SHADOW_WINDING_LIMIT)return 0;
    unsigned low=ix[0],high=low;
    for(unsigned i=1;i<n;i++){if(ix[i]<low)low=ix[i];if(ix[i]>high)high=ix[i];}
    if(high-low>=SHADOW_WINDING_LIMIT)return 0;
    j->low=j->point_at=low;j->high=high;j->count=n;j->face_at=0;memset(j->classes,0,sizeof j->classes);
    j->held_lens=NULL;j->moved=view!=NULL;j->translation=0;
    if(view){for(unsigned i=0;i<12;i++)j->m[i]=shadow_ge_value(view[i]);
        j->translation=fabsf(j->m[3])+fabsf(j->m[7])+fabsf(j->m[11]);}
    j->lens[0]=240.f*projection[0];j->lens[1]=136.f*projection[1];
    j->bound=240.f+(j->lens[0]>j->lens[1]?j->lens[0]:j->lens[1]);
    j->depth[0]=projection[2];j->depth[1]=projection[3];return 1;
}
/* Yield between bounded slices when running on the Media Engine. */
static inline int shadow_winding_step(ShadowWindingJob *j,const float (*vertices)[3],const uint16_t *ix)
{
    if(j->point_at<=j->high) {
        unsigned end=j->point_at+32;if(end>j->high+1)end=j->high+1;
        for(;j->point_at<end;j->point_at++) {
            const float *v=vertices[j->point_at],*p=v;float moved[3];
            if(j->moved) {
                const float *m=j->m;
                for(unsigned k=0;k<3;k++)moved[k]=m[4*k]*v[0]+m[4*k+1]*v[1]+m[4*k+2]*v[2]+m[4*k+3];
                p=moved;
            }
            float w=-p[2],error=(1.f+j->translation+fabsf(v[0])+fabsf(v[1])+fabsf(v[2]))*.0002f;
            ShadowScreenPoint *q=&j->point[j->point_at-j->low];*q=(ShadowScreenPoint){.error=-1};
            if(!(w>4.f*error))continue;
            float z=p[2]*j->depth[0]+j->depth[1];
            if(!(fabsf(z)<w-error*(2.f+fabsf(j->depth[0]))))continue;
            /* Allow float24 matrix arithmetic and 4-bit screen coordinates,
               including the half-resolution diagnostic viewport. Outside
               and near-boundary vertices need no perspective divide. */
            float x=p[0]*j->lens[0],y=-p[1]*j->lens[1],hx=240.f*w,hy=136.f*w;
            float margin=error*j->bound+.25f*w;
            q->outside=(x< -hx-margin)|((x>hx+margin)<<1)|((y< -hy-margin)<<2)|((y>hy+margin)<<3);
            /* A skater can replay at a later camera and translated root.
               Certify its exterior tail for the widest existing camera guard.
               Facing still belongs exclusively to the exact capture view. */
            if(j->held_lens && q->outside)q->outside=shadow_screen_tiers(v,j->held_lens)>>4;
            if(fabsf(x)<hx-margin && fabsf(y)<hy-margin) {
                float inv=1.f/w;q->x=x*inv;q->y=y*inv;
                q->error=.25f+1.334f*error*j->bound*inv;
            }
        }
        return 0;
    }
    unsigned end=j->face_at+96;if(end>j->count)end=j->count;
    for(;j->face_at<end;j->face_at+=3) {
        const uint16_t *tri=ix+j->face_at;
        const ShadowScreenPoint *a=&j->point[tri[0]-j->low],*b=&j->point[tri[1]-j->low],*c=&j->point[tri[2]-j->low];
        unsigned keep=3;
        if(a->outside & b->outside & c->outside)keep=0;
        else if(a->error>0 && b->error>0 && c->error>0) {
            float x=b->x-a->x,y=b->y-a->y,u=c->x-a->x,v=c->y-a->y;
            float e=a->error+b->error,f=a->error+c->error;
            float tolerance=e*(fabsf(u)+fabsf(v))+f*(fabsf(x)+fabsf(y))+2.f*e*f;
            float area=x*v-y*u;
            if(area>tolerance)keep=1;
            else if(area< -tolerance)keep=2;
        }
        j->mask[j->face_at/3]=(unsigned char)keep;j->classes[keep]+=3;
    }
    return j->face_at==j->count;
}
static inline void shadow_winding_pack(const ShadowWindingJob *j,const uint16_t *ix,uint16_t *dst,ShadowCityWindings *out)
{
    unsigned front=j->classes[1]+j->classes[3],back=j->classes[3]+j->classes[2];
    unsigned at[4]={front+j->classes[2],0,front,j->classes[1]};
    for(unsigned i=0;i<j->count;i+=3){
        unsigned k=j->mask[i/3];memcpy(dst+at[k],ix+i,3*sizeof *ix);at[k]+=3;
    }
    out->front=front;out->back_first=j->classes[1];out->back=back;out->valid=1;
}
#endif
