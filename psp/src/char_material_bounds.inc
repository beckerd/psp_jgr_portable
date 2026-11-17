static const Chars *material_bounds_bank;
static const CharMaterialBounds *material_bounds;
void chars_material_bounds_scope(const Chars *c,const CharMaterialBounds *bounds)
{material_bounds_bank=c;material_bounds=bounds;}
CharMaterialBounds *chars_material_bounds_create(const Chars *c)
{
    if(!c || !c->h || c->vert_stride<28 || !c->h->n_bones || c->h->n_bones>65536)return NULL;
    CharMaterialBounds *boxes=malloc(c->h->n_bones*sizeof *boxes);if(!boxes)return NULL;
    for(unsigned i=0;i<c->h->n_bones;i++)for(unsigned a=0;a<3;a++) {
        boxes[i].center[a]=INFINITY;boxes[i].extent[a]=-INFINITY;
    }
    for(unsigned ci=0;ci<c->h->n_chars;ci++) {
        const JgcChar *ch=c->chars+ci;
        if(ch->bone0>c->h->n_bones || ch->nbones>c->h->n_bones-ch->bone0)goto invalid;
        for(unsigned bi=0;bi<ch->nbones;bi++) {
            const JgcBone *bone=c->bones+ch->bone0+bi;
            if(bone->batch0>c->h->n_batches || bone->nbatch>c->h->n_batches-bone->batch0)goto invalid;
            for(unsigned j=0;j<bone->nbatch;j++) {
                const JgcBatch *b=c->batch+bone->batch0+j;
                if(b->vert_off>c->h->n_verts || b->n_vert>c->h->n_verts-b->vert_off)goto invalid;
                for(unsigned k=0;k<b->n_vert;k++) {
                    const unsigned char *v=chars_batch_vertices(c,b)+k*c->vert_stride;
                    unsigned short owner;float xyz[3];memcpy(&owner,v+24,2);memcpy(xyz,v+12,12);
                    if(owner>=ch->nbones)owner=0;
                    CharMaterialBounds *box=boxes+ch->bone0+owner;
                    for(unsigned a=0;a<3;a++) {
                        if(!isfinite(xyz[a]))goto invalid;
                        if(xyz[a]<box->center[a])box->center[a]=xyz[a];
                        if(xyz[a]>box->extent[a])box->extent[a]=xyz[a];
                    }
                }
            }
        }
    }
    for(unsigned i=0;i<c->h->n_bones;i++)for(unsigned a=0;a<3;a++) {
        float low=boxes[i].center[a],high=boxes[i].extent[a];
        if(!isfinite(low)){boxes[i].center[a]=0;boxes[i].extent[a]=-1;continue;}
        float center=low*.5f+high*.5f;
        boxes[i].center[a]=center;
        boxes[i].extent[a]=fmaxf(center-low,high-center)+.01f+(fabsf(center)+fabsf(low)+fabsf(high))*1e-6f;
        if(!isfinite(boxes[i].extent[a]))goto invalid;
    }
    return boxes;
invalid:free(boxes);return NULL;
}
