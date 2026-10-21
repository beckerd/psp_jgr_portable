/* Shibuya's set-placed buses/cars have independent, untextured shadow
   batches. Lift those vertices once, before building render bounds. The
   authored bodies, placements, paint, indices and materials stay intact. */
#define STAGE_PARKED_SHADOW_LIFT .25f
static int stage_offset_parked_shadows(Stage *s,const char *path)
{
    const char *name=strrchr(path,'/');name=name ? name+1:path;
    if(strcmp(name,"stage1_obj.jgs") || s->h->n_obj!=36 || s->h->n_batch!=54 ||
       visibility_hash(2166136261u,s->base,s->h->off_vert)!=0x69ba0c37u)return 0;
    int state=-1;
    /* Validate the complete selection before writing. Both LOD halves have
       18 type slots; type 1 is a different prop and 9..17 are placeholders.
       Reject changed geometry and shared ranges instead of moving a body. */
    for(unsigned oi=0;oi<36;oi++) {
        unsigned type=oi%18;if(type==1 || type>=9)continue;
        const JgsObj *o=s->obj+oi;const JgsBatch *b=s->batch+o->first_batch;
        if(o->n_batch!=3 || b->flags!=13 || b->n_vert!=(oi==0 ? 6:4) ||
           b->n_idx!=3u*(b->n_vert-2u))return 0;
        for(unsigned bi=0;bi<s->h->n_batch;bi++) {
            const JgsBatch *other=s->batch+bi;
            if(other!=b && other->vert_off<b->vert_off+b->n_vert &&
               b->vert_off<other->vert_off+other->n_vert)return 0;
        }
        const JgsVert *v=stage_batch_vertices(s,b);
        for(unsigned j=0;j<b->n_vert;j++) {
            int lifted=fabsf(v[j].y-(.01f+STAGE_PARKED_SHADOW_LIFT))<.00001f;
            if(v[j].color!=0x65000000u || !isfinite(v[j].y) ||
               (!lifted && fabsf(v[j].y-.01f)>=.00001f) ||
               (state>=0 && state!=lifted))return 0;
            state=lifted;
            float x=v[j].x-o->cx,z=v[j].z-o->cz;
            float y=v[j].y+(lifted ? 0.f:STAGE_PARKED_SHADOW_LIFT)-o->cy;
            /* These shadows move inward inside the original vehicle sphere. */
            if(!isfinite(x*x+y*y+z*z) || x*x+y*y+z*z>o->r*o->r)return 0;
        }
    }
    if(!state)for(unsigned oi=0;oi<36;oi++) {
        unsigned type=oi%18;if(type==1 || type>=9)continue;
        const JgsBatch *b=s->batch+s->obj[oi].first_batch;
        JgsVert *v=(JgsVert *)stage_batch_vertices(s,b);
        for(unsigned j=0;j<b->n_vert;j++)v[j].y+=STAGE_PARKED_SHADOW_LIFT;
    }
    return 16;
}
