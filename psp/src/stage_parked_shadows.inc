/* Verified parked-vehicle planes in all city banks that contain them.
   Apply before render bounds are built; body geometry and materials stay
   intact. Mascot-statue shadows are outside this vehicle-only calibration. */
#include "vehicle_shadow.h"
#define JGR_VEHICLE_SHADOW_JGS
#include "vehicle_shadow_data.inc"
#undef JGR_VEHICLE_SHADOW_JGS
#define STAGE_PARKED_SHADOW_LIFT VEHICLE_SHADOW_LIFT
static int stage_offset_parked_shadows(Stage *s,const char *path)
{
    const VehicleShadowBank *bank=vehicle_shadow_bank(path,s->base,s->h->off_vert,
        vehicle_shadow_banks,sizeof vehicle_shadow_banks/sizeof *vehicle_shadow_banks);
    if(!bank)return 0;
    unsigned count=0;int state=0;
    for(unsigned oi=0;oi<s->h->n_obj;oi++) {
        const JgsObj *o=s->obj+oi;
        for(unsigned bi=o->first_batch;bi<o->first_batch+o->n_batch;bi++) {
            const JgsBatch *b=s->batch+bi;
            if(!(b->flags&JGS_B_NOTEX))continue;
            const JgsVert *v=stage_batch_vertices(s,b);
            int current=vehicle_shadow_plane((const void *)v,sizeof *v,b->n_vert,VEHICLE_SHADOW_LIFT);
            if(!current)continue;
            if((state && state!=current) || b->n_idx!=3u*(b->n_vert-2u))return 0;
            state=current;count++;
            for(unsigned j=0;j<s->h->n_batch;j++) {
                const JgsBatch *other=s->batch+j;
                if(j!=bi && other->vert_off<b->vert_off+b->n_vert &&
                   b->vert_off<other->vert_off+other->n_vert)return 0;
            }
            for(unsigned j=0;j<b->n_vert;j++) {
                float x=v[j].x-o->cx,z=v[j].z-o->cz;
                float y=v[j].y+(state==1 ? VEHICLE_SHADOW_LIFT:0.f)-o->cy;
                if(x*x+y*y+z*z>o->r*o->r)return 0;
            }
        }
    }
    if(count!=bank->count)return 0; /* Entire selection validated before writes. */
    if(state==1)for(unsigned oi=0;oi<s->h->n_obj;oi++) {
        const JgsObj *o=s->obj+oi;
        for(unsigned bi=o->first_batch;bi<o->first_batch+o->n_batch;bi++) {
            const JgsBatch *b=s->batch+bi;unsigned char *v=(void *)stage_batch_vertices(s,b);
            if((b->flags&JGS_B_NOTEX) && vehicle_shadow_plane(v,sizeof(JgsVert),b->n_vert,VEHICLE_SHADOW_LIFT)==1)
                vehicle_shadow_move(v,sizeof(JgsVert),b->n_vert,VEHICLE_SHADOW_LIFT);
        }
    }
    return (int)count;
}

/* The certified Shibuya prop bank already contains the same bus footprint
   as a quad in the far model. Bind it after both decals have been lifted.
   Geometry pages own their storage independently of these batch references. */
static void stage_bind_shibuya_bus_shadow(Stage *s)
{
    unsigned near=s->obj[0].first_batch,far=s->obj[18].first_batch;
    s->batch[near]=s->batch[far];
    if(s->geometry)s->geometry[near]=s->geometry[far];
}
