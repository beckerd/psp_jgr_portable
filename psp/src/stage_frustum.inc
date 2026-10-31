/* Retain individual, immutable city-bound decisions. Each frame accumulates
   an outward bound on plane movement over eight nested world-space cubes.
   A cache hit is one deadline comparison, not another six-plane box test.
   A retained offscreen proof skips current distance/child preparation.
   Source/LOD selection, visible-object distance, guards and occlusion stay live. */
#define FRUSTUM_BUCKETS 8u
#define FRUSTUM_GROUP_SLOTS 128u
typedef struct {unsigned until;unsigned short key,bits;} FrustumEntry;
static unsigned stage_frustum_bucket(const FrustumEntry *e){return (e->bits>>7)&7u;}
static int stage_frustum_result(const FrustumEntry *e){unsigned code=e->bits&127u;return code==127u ? -1:(int)code;}
static FrustumEntry frustum_entries[FRUSTUM_GROUP_SLOTS];
#define FRUSTUM_OBJECTS 3072u
static unsigned frustum_objects[FRUSTUM_OBJECTS];
static struct {
    const Stage *owner;const unsigned char *base;
    const void *objects,*batches,*groups;
    float origin[3],planes[2][6][4],rounding[2][FRUSTUM_BUCKETS];
    unsigned travel[2][FRUSTUM_BUCKETS];
    unsigned valid,active,tracking,settled;
} frustum_motion;
static unsigned frustum_work[6];
typedef char FrustumBudgetFits[(sizeof frustum_entries+sizeof frustum_objects+sizeof frustum_motion+sizeof frustum_work+64<=STAGE_FRUSTUM_BYTES)?1:-1];
void stage_frustum_totals(unsigned out[6]){memcpy(out,frustum_work,sizeof frustum_work);}
static void stage_frustum_forget(void)
{
    frustum_motion.valid=frustum_motion.active=frustum_motion.tracking=0;
    memset(frustum_entries,0,sizeof frustum_entries);memset(frustum_objects,0,sizeof frustum_objects);frustum_work[5]++;
}
static void stage_frustum_begin(const Stage *s,const float visible[6][4])
{
    frustum_motion.active=0;
    /* Only loaded city geometry is immutable. Props and synthetic/debug
       callers continue to use the original bounds path. */
    if(!s->base || source_render.owner!=s || !source_render.h)return;
    const float (*planes[2])[4]={visible,stage_prepared.planes};
    if(frustum_motion.tracking && frustum_motion.owner==s && frustum_motion.base==s->base) {
        int fast=0;
        for(unsigned p=0;p<6 && !fast;p++)for(unsigned k=0;k<4;k++) {
            float delta=fabsf(visible[p][k]-frustum_motion.planes[0][p][k]);
            if(!isfinite(delta) || delta>(k==3 ? 80.f:.025f)){fast=1;break;}
        }
        if(fast) {
            /* No cache is read during rapid motion. Retire its generation
               now, but clear storage only when smooth movement resumes. */
            memcpy(frustum_motion.planes[0],visible,sizeof frustum_motion.planes[0]);
            frustum_motion.valid=0;frustum_motion.settled=0;frustum_work[0]++;return;
        }
        if(!frustum_motion.valid && frustum_motion.settled<2) {
            frustum_motion.settled++;
            memcpy(frustum_motion.planes[0],visible,sizeof frustum_motion.planes[0]);
            frustum_work[0]++;return;
        }
    }

    int reset=!frustum_motion.valid || frustum_motion.owner!=s || frustum_motion.base!=s->base ||
        frustum_motion.objects!=s->obj || frustum_motion.batches!=s->batch_bounds || frustum_motion.groups!=s->group_bounds;
    if(!reset)for(unsigned d=0;d<2;d++)if(frustum_motion.travel[d][FRUSTUM_BUCKETS-1]>0x00ef0000u)reset=1;
    if(reset) {
        stage_frustum_forget();
        if(!visibility_camera(stage_prepared.clip,frustum_motion.origin))return;
        frustum_motion.owner=s;frustum_motion.base=s->base;
        frustum_motion.objects=s->obj;frustum_motion.batches=s->batch_bounds;frustum_motion.groups=s->group_bounds;
        memset(frustum_motion.travel,0,sizeof frustum_motion.travel);
    }
    float largest_step=0,steps[2][FRUSTUM_BUCKETS]={{0}};
    int shared=!memcmp(planes[0],planes[1],sizeof frustum_motion.planes[0]) &&
        (reset || !memcmp(frustum_motion.planes[0],frustum_motion.planes[1],sizeof frustum_motion.planes[0]));
    for(unsigned d=0;d<2;d++) {
        int changed=reset || memcmp(planes[d],frustum_motion.planes[d],sizeof frustum_motion.planes[d]);
        if(!changed)continue;
        if(d==1 && shared) {
            memcpy(steps[d],steps[0],sizeof steps[d]);
            memcpy(frustum_motion.rounding[d],frustum_motion.rounding[0],sizeof frustum_motion.rounding[d]);
        } else {
            float shift[6],slope[6],round_base=0,round_slope=0;
            for(unsigned p=0;p<6;p++) {
                const float *now=planes[d][p],*old=frustum_motion.planes[d][p];
                float coefficient=fabsf(now[0])+fabsf(now[1])+fabsf(now[2]);
                if(!isfinite(coefficient+fabsf(now[3]))){stage_frustum_forget();return;}
                float drift=reset ? 0:now[3]-old[3],scale=fabsf(now[3])+(reset ? 0:fabsf(old[3]));
                slope[p]=0;
                for(unsigned k=0;k<3;k++) {
                    float delta=reset ? 0:now[k]-old[k];
                    slope[p]+=fabsf(delta);drift+=delta*frustum_motion.origin[k];
                    scale+=fabsf(now[k]*frustum_motion.origin[k]);
                    if(!reset){scale+=fabsf(old[k]*frustum_motion.origin[k]);coefficient+=fabsf(old[k]);}
                }
                shift[p]=fabsf(drift);
                if(scale>round_base)round_base=scale;
                if(coefficient>round_slope)round_slope=coefficient;
            }
            for(unsigned b=0;b<FRUSTUM_BUCKETS;b++) {
                float radius=(float)(256u<<b),step=0;
                float round=.25f+64.f*FLT_EPSILON*(1.f+round_base+round_slope*radius);
                frustum_motion.rounding[d][b]=round;
                for(unsigned p=0;p<6;p++){float v=shift[p]+slope[p]*radius;if(v>step)step=v;}
                steps[d][b]=step+round;
            }
        }
        if(!reset)for(unsigned b=0;b<FRUSTUM_BUCKETS;b++) {
            float step=steps[d][b];
            if(!isfinite(step) || step>=1048576.f){stage_frustum_forget();return;}
            /* Integer travel is rounded outward and cannot lose increments
               after a long session. Each stored deadline stays below wrap. */
            frustum_motion.travel[d][b]+=(unsigned)step+1u;
        }
        if(!reset && steps[d][2]>largest_step)largest_step=steps[d][2];
        memcpy(frustum_motion.planes[d],planes[d],sizeof frustum_motion.planes[d]);
    }
    frustum_motion.valid=frustum_motion.tracking=1;
    /* Rapid turns have little reusable margin. Avoid paying to manufacture
       certificates that are likely to expire before their next request. */
    frustum_motion.active=largest_step<64.f;frustum_work[0]++;
}
static inline __attribute__((always_inline)) FrustumEntry *stage_frustum_slot(unsigned key)
{
    FrustumEntry *entry=frustum_entries+2u*((key^(key>>5))&((FRUSTUM_GROUP_SLOTS/2)-1));
    if(entry[0].key==key)return entry;
    if(entry[1].key==key)return entry+1;
    unsigned first=frustum_motion.travel[1][stage_frustum_bucket(entry)],last=frustum_motion.travel[1][stage_frustum_bucket(entry+1)];
    if(entry[0].until<=first)return entry;
    if(entry[1].until<=last)return entry+1;
    return entry+(entry[1].until-last<entry[0].until-first);
}
static void stage_frustum_store(FrustumEntry *entry,unsigned key,int result,
                                const float center[3],const float extent[3],float margin)
{
    unsigned bucket=stage_frustum_bucket(entry);
    if(entry->key!=key) {
        float reach=0;
        for(unsigned k=0;k<3;k++) {
            float r=fabsf(center[k]-frustum_motion.origin[k])+extent[k];
            if(!isfinite(r) || extent[k]<0){entry->key=0;return;}
            if(r>reach)reach=r;
        }
        bucket=0;
        while(bucket<FRUSTUM_BUCKETS && reach>(float)(256u<<bucket))bucket++;
        if(bucket==FRUSTUM_BUCKETS){entry->key=0;return;}
    }
    margin-=frustum_motion.rounding[1][bucket];
    entry->key=0;entry->until=0;
    if(!isfinite(margin) || !(margin>1.f) || key>65535u)return;
    if(margin>1048576.f)margin=1048576.f;
    entry->until=frustum_motion.travel[1][bucket]+(unsigned)margin;
    entry->bits=(unsigned short)((result<0 ? 127u:(unsigned)result)|(bucket<<7));entry->key=(unsigned short)key;
}
static int __attribute__((noinline)) stage_frustum_group_build(FrustumEntry *entry,unsigned key,
    const ClipMathPlanes *planes,const float center[3],const float extent[3])
{
    float margin;int result=clip_math_box_certificate(planes,center,extent,&margin);
    stage_frustum_store(entry,key,result,center,extent,margin);
    return result;
}
static inline __attribute__((always_inline)) int stage_frustum_group(unsigned key,const ClipMathPlanes *planes,
    const float center[3],const float extent[3])
{
    if(!frustum_motion.active) {
        if(!clip_math_box_visible(planes,center,extent))return -1;
        return (int)clip_math_box_guard(planes,center,extent,63);
    }
    frustum_work[3]++;
    FrustumEntry *entry=stage_frustum_slot(key);
    if(entry->key==key && entry->until>frustum_motion.travel[1][stage_frustum_bucket(entry)]) {
        frustum_work[4]++;return stage_frustum_result(entry);
    }
    return stage_frustum_group_build(entry,key,planes,center,extent);
}
/* A proven offscreen object can bypass the remaining distance and child
   preparation entirely. Accepted objects keep the original fast VFPU path;
   certificate construction adds work only when a bound actually rejects. */
static inline __attribute__((always_inline)) unsigned stage_frustum_rejected(unsigned i,int boxes)
{
    if(!frustum_motion.active || i>=FRUSTUM_OBJECTS)return 0;
    frustum_work[1]++;
    unsigned word=frustum_objects[i],kind=word>>27,bucket=(word>>24)&7u;
    if((kind==1 || (kind==2 && boxes)) && (word&0xffffffu)>frustum_motion.travel[0][bucket]) {
        frustum_work[2]++;return kind;
    }
    return 0;
}
static void __attribute__((noinline)) stage_frustum_reject_store(unsigned i,unsigned kind,
    const float center[3],const float *extent,float margin)
{
    unsigned word=frustum_objects[i],bucket=(word>>24)&7u;
    if((word>>27)!=kind) {
        float reach=0;
        for(unsigned k=0;k<3;k++) {
            float r=fabsf(center[k]-frustum_motion.origin[k])+(extent ? extent[k]:0);
            if(!isfinite(r) || (extent && extent[k]<0)){frustum_objects[i]=0;return;}
            if(r>reach)reach=r;
        }
        bucket=0;while(bucket<FRUSTUM_BUCKETS && reach>(float)(256u<<bucket))bucket++;
        if(bucket==FRUSTUM_BUCKETS){frustum_objects[i]=0;return;}
    }
    word=(kind<<27)|(bucket<<24);frustum_objects[i]=word;
    margin-=frustum_motion.rounding[0][bucket];
    if(!isfinite(margin) || !(margin>1.f))return;
    if(margin>65535.f)margin=65535.f;
    frustum_objects[i]=word|(frustum_motion.travel[0][bucket]+(unsigned)margin);
}
static inline __attribute__((always_inline)) int stage_frustum_object_sphere(unsigned i,const ClipMathPlanes *planes,
    const JgsObj *object,float radius)
{
    if(!frustum_motion.active || i>=FRUSTUM_OBJECTS)return clip_math_sphere_visible(planes,object,radius);
    float margin;
    int visible=clip_math_sphere_reject_margin(planes,object,radius,&margin);
    if(!visible) {
        float center[3]={object->cx,object->cy,object->cz};
        stage_frustum_reject_store(i,1,center,NULL,margin-64.f*FLT_EPSILON*fabsf(radius));
    }
    return visible;
}
static inline __attribute__((always_inline)) int stage_frustum_object_box(unsigned i,const ClipMathPlanes *planes,const StageBox *box)
{
    if(!frustum_motion.active || i>=FRUSTUM_OBJECTS)return clip_math_box_visible(planes,box->center,box->extent);
    float margin;int visible=clip_math_box_reject_margin(planes,box->center,box->extent,&margin);
    if(!visible)stage_frustum_reject_store(i,2,box->center,box->extent,margin);
    return visible;
}
