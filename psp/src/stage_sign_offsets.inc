/* No draw-time hook, heap allocation, or file reads. The JVO loader has
   already verified the complete original resident geometry. Offline checks
   certify isolated sign fronts, their backing, immutable near/far aliases,
   and unchanged sphere bounds. Expand existing box extents where necessary.
   The pole-mounted traffic signs retain their original alpha-tested material. */
#include "stage_sign_offsets.h"
typedef struct {
    unsigned short object,batch,index,vertex,count,alias;
} StageSignOffset;
#include "stage_sign_offset_data.inc"
static const Stage *sign_offset_owner;
static const unsigned char *sign_offset_base;

static void stage_sign_offsets_forget(const Stage *s)
{
    if(sign_offset_owner==s){sign_offset_owner=NULL;sign_offset_base=NULL;}
}

static int stage_sign_normal(const Stage *s,const StageSignOffset *r,float n[3])
{
    const JgsBatch *b=s->batch+r->batch;
    const JgsVert *v=stage_batch_vertices(s,b);
    const unsigned short *ix=stage_batch_indices(s,b)+r->index;
    for(unsigned i=0;i<6;i++)if(ix[i]<r->vertex || ix[i]-r->vertex>=r->count)return 0;
    float a[3]={v[ix[1]].x-v[ix[0]].x,v[ix[1]].y-v[ix[0]].y,v[ix[1]].z-v[ix[0]].z};
    float c[3]={v[ix[2]].x-v[ix[0]].x,v[ix[2]].y-v[ix[0]].y,v[ix[2]].z-v[ix[0]].z};
    n[0]=a[1]*c[2]-a[2]*c[1];n[1]=a[2]*c[0]-a[0]*c[2];n[2]=a[0]*c[1]-a[1]*c[0];
    float length=sqrtf(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
    if(!isfinite(length) || length<1e-5f)return 0;
    for(unsigned k=0;k<3;k++)n[k]/=length;
    return 1;
}

int stage_apply_sign_offsets(Stage *s)
{
    unsigned count=sizeof stage_sign_offsets/sizeof *stage_sign_offsets;
    if(!s || !s->base)return 0;
    if(sign_offset_owner==s && sign_offset_base==s->base)return (int)count;
    if(visibility_owner!=s->base ||
       ((const StageVisibilityHeader *)visibility_arena)->key!=stage_sign_key)return 0;
    /* Validate the entire selection before writing any vertex. Aliases use
       the same authored vertex range, but may have separate paged storage. */
    for(unsigned i=0;i<count;i++) {
        const StageSignOffset *r=stage_sign_offsets+i;
        if(r->object>=s->h->n_obj || r->batch>=s->h->n_batch || r->count!=4)return -1;
        const JgsObj *o=s->obj+r->object;const JgsBatch *b=s->batch+r->batch;
        /* Atlas 179 is the mixed traffic-sign cutout sheet. Its reviewed
           sign fronts alone are selected by the bank-bound table. */
        unsigned expected_flags=b->tex==179 ? JGS_B_ALPHA:0;
        if((o->flags&~JGS_O_FAR) || b->flags!=expected_flags || r->batch<o->first_batch ||
           r->batch-o->first_batch>=o->n_batch || r->index+6u>b->n_idx ||
           r->vertex+r->count>b->n_vert || r->alias>i)return -1;
        if(r->alias) {
            const StageSignOffset *a=stage_sign_offsets+r->alias-1;
            const JgsBatch *ab=s->batch+a->batch;
            if(a->count!=r->count || ab->vert_off+a->vertex!=b->vert_off+r->vertex)return -1;
        }
        float normal[3];if(!stage_sign_normal(s,r,normal))return -1;
    }
    gfx_wait_idle();
    StageBox *boxes=(void *)(visibility_arena+sizeof(StageVisibilityHeader));
    for(unsigned i=0;i<count;i++) {
        const StageSignOffset *r=stage_sign_offsets+i;const JgsBatch *b=s->batch+r->batch;
        JgsVert *v=(JgsVert *)stage_batch_vertices(s,b)+r->vertex;
        int shared=0;
        if(r->alias) {
            const StageSignOffset *a=stage_sign_offsets+r->alias-1;
            shared=v==stage_batch_vertices(s,s->batch+a->batch)+a->vertex;
        }
        if(!shared) {
            float n[3];stage_sign_normal(s,r,n);
            for(unsigned j=0;j<r->count;j++) {
                v[j].x+=STAGE_SIGN_OFFSET*n[0];
                v[j].y+=STAGE_SIGN_OFFSET*n[1];
                v[j].z+=STAGE_SIGN_OFFSET*n[2];
            }
        }
        /* Sphere and clip-group bounds stay conservative by calibration.
           Preserve all centers and grow only boxes that need it. This also
           covers shared near/far storage without applying a second offset. */
        for(unsigned j=0;j<r->count;j++) {
            float p[3]={v[j].x,v[j].y,v[j].z};
            for(unsigned k=0;k<3;k++) {
                float d=fabsf(p[k]-boxes[r->object].center[k]);
                if(d>boxes[r->object].extent[k])boxes[r->object].extent[k]=d+.002f;
                if(s->batch_bounds && visibility_batch_extents && r->batch<visibility_batch_count) {
                    d=fabsf(p[k]-(&s->batch_bounds[r->batch].cx)[k]);
                    if(d>visibility_batch_extents[r->batch][k])
                        visibility_batch_extents[r->batch][k]=d+.002f;
                }
            }
        }
    }
    sceKernelDcacheWritebackAll();stage_prepared_forget();visibility_selection.valid=0;
    sign_offset_owner=s;sign_offset_base=s->base;
    return (int)count;
}
