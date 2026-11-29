#include "grind_city_address.h"

/* Fold an axis at load time when the whole batch lies in one mirror tile.
   Across tile boundaries, use the GE's ordinary repeat on the original image. */
enum { GRIND_ADDRESS_TEXTURES=132, GRIND_KEEP_SAMPLER=255 };
typedef struct StageUvCopy {
    struct StageUvCopy *next;
    JgsVert vertices[] __attribute__((aligned(16)));
} StageUvCopy;
typedef struct StageGrindAddress {
    StageUvCopy *copies;
    unsigned source_geometry_key,adjusted_geometry_key;
    int contiguous;
    unsigned char mode[GRIND_CITY_ADDRESS_BATCHES];
} StageGrindAddress;
typedef struct {
    float scale[2],offset[2];
    unsigned char mode;
} StageUvPlan;
static unsigned stage_geometry_fingerprint(const Stage *s);

static float stage_fold_uv(float coordinate,int tile)
{return tile&1 ? (float)(tile+1)-coordinate:coordinate-(float)tile;}

static const StageUvPlan stage_uv_identity={{1,1},{0,0},GRIND_KEEP_SAMPLER};
static StageUvPlan stage_uv_plan(const Stage *s,const JgsBatch *b,const GrindCityBatchAddress *row)
{
    StageUvPlan plan=stage_uv_identity;
    if(!row->source_wraps || !b->n_vert || (b->flags&JGS_B_NOTEX) || b->tex>=130)return plan;
    if(row->uv_divisors!=1 && row->uv_divisors!=2)return plan;
    float factor=row->uv_divisors==1 ? 255.f/256.f:1023.f/1024.f;
    plan.scale[0]=plan.scale[1]=factor;
    unsigned mode;
    if(!(row->source_wraps&(row->source_wraps-1)))mode=__builtin_ctz((unsigned)row->source_wraps);
    else if((row->equivalent_mode&0xf0u)==0x80u)mode=row->equivalent_mode&15u;
    else{
        unsigned rule=row->equivalent_mode;
        if(b->tex==71 && row->source_wraps==5 && (rule&0xc0)==GRIND_CITY_CLAMP_RUN &&
           (rule&63) && 3u*(rule&63)<b->n_idx)plan.mode=(unsigned char)rule;
        return plan; /* The fixed-point divisor is independent of the addressing flags. */
    }
    plan.mode=mode&3;
    const JgsVert *v=stage_batch_vertices(s,b);
    for(unsigned axis=0;axis<2;axis++){
        unsigned clamp=2u>>axis;
        if((mode&(8u>>axis))==0 || (mode&clamp))continue;
        float lo=INFINITY,hi=-INFINITY;
        for(unsigned j=0;j<b->n_vert;j++){
            float q=(axis ? v[j].v:v[j].u)*factor;
            lo=fminf(lo,q);hi=fmaxf(hi,q);
        }
        if(!(lo>=-65535.f && hi<=65535.f))return stage_uv_identity;
        int tile=(int)floorf(lo);
        if(hi<=(float)(tile+1)){
            plan.mode|=clamp;
            plan.scale[axis]=tile&1 ? -factor:factor;
            plan.offset[axis]=stage_fold_uv(0.f,tile);
        }
    }
    return plan;
}

/* Some compact near/far meshes overlap only part of a vertex span. Keep
   the original positions, colors and indices when the other material needs
   a different UV transform. All ordinary batches retain their addresses. */
static int stage_private_uv_span(Stage *s,unsigned index)
{
    const JgsBatch *b=s->batch+index;
    if(!s->geometry){
        s->geometry=malloc(s->h->n_batch*sizeof *s->geometry);
        if(!s->geometry)return 0;
        for(unsigned i=0;i<s->h->n_batch;i++)
            s->geometry[i]=(StageBatchGeometry){s->vert+s->batch[i].vert_off,s->idx+s->batch[i].idx_off};
        s->grind_address->contiguous=1;
    }
    StageUvCopy *copy=memalign(16,sizeof *copy+b->n_vert*sizeof(JgsVert));
    if(!copy)return 0;
    copy->next=s->grind_address->copies;s->grind_address->copies=copy;
    memcpy(copy->vertices,s->geometry[index].vertices,b->n_vert*sizeof(JgsVert));
    s->geometry[index].vertices=copy->vertices;
    return 1;
}

static void stage_prepare_grind_address(Stage *s)
{
    if(s->h->n_tex!=GRIND_ADDRESS_TEXTURES || s->h->n_batch!=GRIND_CITY_ADDRESS_BATCHES ||
       s->h->n_vert!=22898 || stage_mip_hash(s->base,s->h->off_vert)!=GRIND_CITY_ADDRESS_KEY)return;
    GrindCityAddress *source=malloc(sizeof *source);
    if(!source)return;
    if(!grind_city_address_read(source,"data/cache/" GRIND_CITY_ADDRESS_FILE,GRIND_CITY_ADDRESS_KEY,s->h->n_batch)){
        free(source);return;
    }
    StageUvPlan *plans=malloc(s->h->n_batch*sizeof *plans);
    unsigned short *owner=malloc(s->h->n_vert*sizeof *owner);
    if(!plans || !owner){free(source);free(plans);free(owner);return;}
    s->grind_address=calloc(1,sizeof *s->grind_address);
    if(!s->grind_address){free(source);free(plans);free(owner);return;}
    s->grind_address->source_geometry_key=stage_geometry_fingerprint(s);
    for(unsigned i=0;i<s->h->n_batch;i++){
        plans[i]=stage_uv_plan(s,s->batch+i,source->rows+i);
        if(!(i&63))asset_progress();
    }
    free(source);
    unsigned char independent[GRIND_CITY_ADDRESS_BATCHES]={0};
    /* Group shared vertices before modifying any. Resolve a conflicting
       material in private storage, or retain the common UVs on low memory. */
    int changed;
    do{
        memset(owner,0,s->h->n_vert*sizeof *owner);changed=0;
        for(unsigned i=0;i<s->h->n_batch;i++){
            const JgsBatch *b=s->batch+i;
            if(independent[i])continue;
            for(unsigned j=b->vert_off;j<b->vert_off+b->n_vert;j++){
                if(!owner[j]){owner[j]=(unsigned short)(i+1);continue;}
                StageUvPlan *a=plans+owner[j]-1,*other=plans+i;
                if(!memcmp(a->scale,other->scale,sizeof a->scale) &&
                   !memcmp(a->offset,other->offset,sizeof a->offset))continue;
                if(stage_private_uv_span(s,i)){independent[i]=1;changed=1;break;}
                *a=*other=stage_uv_identity;changed=1;
            }
        }
    }while(changed);
    for(unsigned i=0;i<s->h->n_batch;i++){
        const JgsBatch *b=s->batch+i;
        const StageUvPlan *p=plans+i;
        s->grind_address->mode[i]=p->mode;
        JgsVert *v=(JgsVert *)stage_batch_vertices(s,b);
        for(unsigned j=0;j<b->n_vert;j++)if(independent[i] || owner[b->vert_off+j]==i+1){
            v[j].u=v[j].u*p->scale[0]+p->offset[0];
            v[j].v=v[j].v*p->scale[1]+p->offset[1];
        }
    }
    s->grind_address->adjusted_geometry_key=stage_geometry_fingerprint(s);
    free(plans);free(owner);
}
static unsigned stage_grind_wall_split(const Stage *s,const JgsBatch *b)
{
    if(b->tex!=71 || !s->grind_address)return 0;
    unsigned mode=s->grind_address->mode[b-s->batch];
    return (mode&0xc0)==GRIND_CITY_CLAMP_RUN ? 3u*(mode&63u):0;
}
static void stage_free_grind_address(Stage *s)
{
    if(!s->grind_address)return;
    while(s->grind_address->copies){
        StageUvCopy *p=s->grind_address->copies;s->grind_address->copies=p->next;free(p);
    }
    free(s->grind_address);s->grind_address=NULL;
}
