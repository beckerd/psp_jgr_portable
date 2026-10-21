/* Traffic and the matching event/movie vehicle meshes. All work is done
   before render/motion bounds or vertex packets are prepared. No added
   geometry, render state, animation channels, allocations or per-frame hook. */
#include "vehicle_shadow.h"
#define JGR_VEHICLE_SHADOW_JGC
#include "vehicle_shadow_data.inc"
#undef JGR_VEHICLE_SHADOW_JGC
static float chars_shadow_lift(const Chars *c,const JgcChar *ch,unsigned owner)
{
    if(owner>=ch->nbones)return 0.f;
    int current=(int)(ch->bone0+owner);float scale=1.f;
    while(current>=(int)ch->bone0) {
        if((unsigned)current>=c->h->n_bones)return 0.f;
        const JgcBone *b=c->bones+current;
        /* Certified chains rotate only around Y. Account for authored scale
           so a large vehicle gets the same 0.25 world-space separation. */
        if(b->parent>=current || (!(b->ev&2) && ((b->ang[0]&65535) || (b->ang[2]&65535))))return 0.f;
        if(!(b->ev&4))scale*=b->scl[1];
        current=b->parent;
    }
    return isfinite(scale) && scale>0.f ? VEHICLE_SHADOW_LIFT/scale:0.f;
}
static int chars_offset_vehicle_shadows(Chars *c,const char *path)
{
    const VehicleShadowBank *bank=vehicle_shadow_bank(path,c->base,c->h->off_verts,
        vehicle_shadow_banks,sizeof vehicle_shadow_banks/sizeof *vehicle_shadow_banks);
    if(!bank || (c->vert_stride!=28 && c->vert_stride!=40))return 0;
    unsigned count=0;int state=0;
    for(unsigned pass=0;pass<2;pass++) {
        for(unsigned ci=0;ci<c->h->n_chars;ci++) {
            const JgcChar *ch=c->chars+ci;
            if(ch->bone0>c->h->n_bones || ch->nbones>c->h->n_bones-ch->bone0)return 0;
            for(unsigned owner=0;owner<ch->nbones;owner++) {
                const JgcBone *bone=c->bones+ch->bone0+owner;
                if(bone->batch0>c->h->n_batches || bone->nbatch>c->h->n_batches-bone->batch0)return 0;
                for(unsigned bi=bone->batch0;bi<bone->batch0+bone->nbatch;bi++) {
                    const JgcBatch *b=c->batch+bi;
                    if(!(b->flags&4) || (b->n_vert!=4 && b->n_vert!=6))continue;
                    if(b->vert_off>c->h->n_verts || b->n_vert>c->h->n_verts-b->vert_off)return 0;
                    unsigned char *v=chars_batch_vertices(c,b);unsigned color;memcpy(&color,v+8,4);
                    if(color!=0x65000000u)continue;
                    float lift=chars_shadow_lift(c,ch,owner);
                    int current=vehicle_shadow_plane(v,c->vert_stride,b->n_vert,lift);
                    if(!current)continue;
                    if(pass){if(state==1)vehicle_shadow_move(v,c->vert_stride,b->n_vert,lift);continue;}
                    if((state && state!=current) || b->n_idx!=3u*(b->n_vert-2u))return 0;
                    state=current;count++;
                    for(unsigned j=0;j<b->n_vert;j++) {
                        unsigned short actual;memcpy(&actual,v+j*c->vert_stride+24,2);
                        if(actual!=owner)return 0;
                    }
                    for(unsigned j=0;j<c->h->n_batches;j++) {
                        const JgcBatch *other=c->batch+j;
                        if(j!=bi && other->vert_off<b->vert_off+b->n_vert &&
                           b->vert_off<other->vert_off+other->n_vert)return 0;
                    }
                }
            }
        }
        if(count!=bank->count)return 0; /* Validate every target before writes. */
    }
    return (int)count;
}
