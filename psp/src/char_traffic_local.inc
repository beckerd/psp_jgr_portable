/* CPU-only local matrices for the explicitly owned traffic pose batch.
   Translation is refreshed for every draw. Rotation/scale use exact value
   checks, so moving roots and fixed far-LOD parts can share prior work.
   Nothing here retains a frame-owned pointer or publishes mutable data to GE. */
#define TRAFFIC_LOCAL_SLOTS 64u
typedef struct {
    float matrix[16] __attribute__((aligned(16)));
    const Chars *bank;
    unsigned ev;
    int angles[3];float scale[3];
} TrafficLocal;
static TrafficLocal traffic_locals[TRAFFIC_LOCAL_SLOTS];
static unsigned traffic_local_victim;
static int traffic_local_enabled=1;
static CharTrafficReuseProfile traffic_reuse_profile;
typedef char TrafficLocalBudget[(sizeof traffic_locals+sizeof traffic_reuse_profile+
    sizeof pose_batch_state+64<=CHAR_TRAFFIC_LOCAL_BYTES)?1:-1];
void chars_traffic_reuse_totals(CharTrafficReuseProfile *out){*out=traffic_reuse_profile;}
static void forget_traffic_locals(const Chars *c)
{for(unsigned i=0;i<TRAFFIC_LOCAL_SLOTS;i++)if(traffic_locals[i].bank==c)traffic_locals[i].bank=NULL;}
static const float *traffic_local_matrix(const Chars *c,const CharPose *pose)
{
    if(!traffic_local_enabled)return NULL;
    /* Only these channels affect the cached portion, so identical fixed
       parts can share it across models as well as vehicle instances. */
    unsigned hash=(unsigned)pose->ang[0]*13u+(unsigned)pose->ang[1]*7u+(unsigned)pose->ang[2]*3u+pose->ev;
    hash^=hash>>8;hash^=hash>>16;
    TrafficLocal *set=traffic_locals+(hash&15u)*4,*slot=NULL;
    for(unsigned i=0;i<4;i++) {
        TrafficLocal *p=set+i;
        if(p->bank==c && p->ev==pose->ev &&
           !memcmp(p->angles,pose->ang,sizeof p->angles) && !memcmp(p->scale,pose->scl,sizeof p->scale)) {
            slot=p;traffic_reuse_profile.reused++;break;
        }
    }
    if(!slot) {
        for(unsigned i=0;i<4;i++)if(!set[i].bank){slot=set+i;break;}
        if(!slot){slot=set+(traffic_local_victim++&3u);traffic_reuse_profile.evicted++;}
        static const float zero[3]={0};
        node_matrix(slot->matrix,pose->ev,zero,pose->ang,pose->scl);
        slot->bank=c;slot->ev=pose->ev;
        memcpy(slot->angles,pose->ang,sizeof slot->angles);memcpy(slot->scale,pose->scl,sizeof slot->scale);
        traffic_reuse_profile.built++;
    }
    for(unsigned axis=0;axis<3;axis++)slot->matrix[axis*4+3]=pose->ev&1u ? 0.f:pose->pos[axis];
    return slot->matrix;
}
