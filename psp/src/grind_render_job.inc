/* Current-pose material work on the scalar ME. The caller owns every bank
   and output arena until both the worker and the displayed GE list retire. */
#include "grind_render_job.h"
#include "char_material_codes.h"
#include "grind_lift_bounds.h"
#include "grind_piece_cache.h"
#include "stage_clip_planes.h"
#include "skyclip.h"

enum {
    GRIND_ENTRY,GRIND_POSE,GRIND_SELECT,GRIND_OWNERS,GRIND_VERTICES,
    GRIND_MOVE,GRIND_CLASSIFY,GRIND_TRIANGLES
};

static const float (*grind_clip_planes(const GrindRenderJob *j,const GrindRenderEntry *e))[4]
{
    if(e->use_guard && j->has_guard)return j->guard;
    return j->has_planes ? j->planes:NULL;
}

static void grind_finish_entry(GrindRenderJob *j,GrindRenderEntry *e,int ready)
{
    if(!ready){
        j->draw_count=e->first_draw;
        j->vertex_count=j->first_vertex;
        j->matrix_count=e->first_matrix;
    }
    e->num_draws=j->draw_count-e->first_draw;
    e->ready=ready;
    j->phase=GRIND_ENTRY;
    j->next++;
}

static int grind_motion_outside(const GrindRenderJob *j,const GrindRenderEntry *e)
{
    const Chars *c=e->bank;
    if(!j->has_planes || e->placement>=31 || !c->motion_radius || c->motion_owner)return 0;
    const float *base=e->root;
    if(base[12]!=0.f || base[13]!=0.f || base[14]!=0.f || base[15]!=1.f)return 0;
    float radius=c->motion_radius[e->model];
    if(!isfinite(radius) || radius<0.f)return 0;
    float extent[3];
    for(unsigned k=0;k<3;k++){
        const float *r=base+4*k;
        extent[k]=radius*sqrtf(r[0]*r[0]+r[1]*r[1]+r[2]*r[2])+.05f;
        if(!isfinite(extent[k]) || !isfinite(r[3]))return 0;
    }
    for(unsigned i=0;i<6;i++){
        const float *p=j->planes[i];float d=p[3];
        for(unsigned k=0;k<3;k++)d+=p[k]*base[k*4+3]+fabsf(p[k])*extent[k];
        if(d<-.05f)return 1;
    }
    return 0;
}

static void grind_pose_bound(GrindRenderJob *j,const float m[16],float radius)
{
    if(radius<0 || j->posed_bounds==2)return;
    j->posed_bounds=1;
    for(unsigned axis=0;axis<3;axis++){
        const float *r=m+4*axis;
        float extent=radius*(fabsf(r[0])+fabsf(r[1])+fabsf(r[2]));
        extent+=.01f+(fabsf(r[3])+extent)*1e-5f;
        if(!isfinite(extent) || !isfinite(r[3])){j->posed_bounds=2;return;}
        float low=r[3]-extent,high=r[3]+extent;
        if(low<j->low[axis])j->low[axis]=low;
        if(high>j->high[axis])j->high[axis]=high;
    }
}

static int grind_pose_outside(const GrindRenderJob *j)
{
    if(j->posed_bounds!=1)return 0;
    for(unsigned i=0;i<6;i++){
        const float *p=j->planes[i];float d=p[3];
        for(unsigned k=0;k<3;k++)d+=p[k]*(p[k]<0 ? j->low[k]:j->high[k]);
        if(d<-.01f)return 1;
    }
    return 0;
}

static void grind_begin_entry(GrindRenderJob *j,GrindRenderEntry *e)
{
    /* Software skinning resolves every submitted world vertex on the worker.
       The next placement may reuse this pose scratch immediately. */
    j->matrix_count=0;e->first_matrix=0;
    e->ready=e->num_draws=0;e->first_draw=j->draw_count;
    j->first_vertex=j->vertex_count;
    const Chars *c=e->bank;
    if(!c || !c->h || (unsigned)e->model>=c->h->n_chars || c->vert_stride!=40 || c->lighting){
        grind_finish_entry(j,e,0);return;
    }
    const JgcChar *ch=c->chars+e->model;
    if(ch->nbones>GRIND_RENDER_BONES || (e->has_pose && !e->pose) ||
       (e->placement>=31 && (ch->nbones!=6 || c->chars[0].nbones!=6 || !c->chars[0].nmotions)) ||
       ch->nbones>j->matrix_capacity-j->matrix_count){
        grind_finish_entry(j,e,0);return;
    }
    j->actor_outside=grind_motion_outside(j,e);
    if(j->actor_outside && !e->cached_passes){grind_finish_entry(j,e,1);return;}
    j->matrix_count+=ch->nbones;
    if(!e->has_pose){
        if(e->placement>=31)chars_sample_prepare(c,c->chars,0,e->frame,&j->cursor);
        else chars_sample_prepare(c,ch,e->motion,e->frame,&j->cursor);
    }
    j->bone=j->part=j->posed_bounds=0;
    for(unsigned k=0;k<3;k++){j->low[k]=INFINITY;j->high[k]=-INFINITY;}
    memset(j->valid,0,sizeof j->valid);
    memcpy(j->direction,j->normal.direction,sizeof j->direction);
    if(!j->normal.raw_direction){
        float *d=j->direction,n=sqrtf(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
        if(n>0)for(unsigned k=0;k<3;k++)d[k]/=n;
    }
    j->phase=GRIND_POSE;
}

static void grind_pose_bone(GrindRenderJob *j,GrindRenderEntry *e,const JgcChar *ch)
{
    unsigned i=j->bone++,id=ch->bone0+i;
    const Chars *c=e->bank;
    CharPose sampled;
    const CharPose *pose;
    if(e->has_pose)pose=e->pose+i;
    else{chars_sample_prepared(&j->cursor,i,&sampled);pose=&sampled;}
    float local[16];
    chars_local_matrix(local,pose->ev,pose->pos,pose->ang,pose->scl);
    int parent=c->bones[id].parent-(int)ch->bone0;
    if(parent>=(int)i){grind_finish_entry(j,e,0);return;}
    float (*mats)[16]=j->matrices+e->first_matrix;
    chars_affine_multiply_distinct(mats[i],parent<0 ? e->root:mats[parent],local);
    float radius=c->render_radius ? c->render_radius[id]:-1.f;
    if(j->has_planes)grind_pose_bound(j,mats[i],radius);
    const float (*planes)[4]=grind_clip_planes(j,e);
    if(planes)material_owner_guard_codes(mats[i],radius,e->bounds && e->placement<31 ? e->bounds+id:NULL,
                                         planes,j->cross+i,j->outside+i);
}

static void grind_begin_vertices(GrindRenderJob *j,GrindRenderEntry *e,const JgcChar *ch,const JgcBatch *b)
{
    if(j->all){j->phase=GRIND_SELECT;return;}
    j->light_mode=(b->flags&8) ? 0:(b->flags>>12)&3;
    if(j->ge_candidate){
        unsigned count=__builtin_popcount(j->owner_bits[0])+__builtin_popcount(j->owner_bits[1]);
        j->ge_candidate=!j->mask && count<=8 ? count:0;
    }
    if(j->ge_candidate){
        unsigned weights=(j->ge_candidate+3u)&~3u;
        unsigned bytes=j->ge_candidate*64u+b->n_vert*(weights+sizeof *j->vertices);
        j->ge_units=(bytes+sizeof *j->vertices-1u)/sizeof *j->vertices;
        if(j->ge_units>j->vertex_capacity-j->vertex_count){grind_finish_entry(j,e,0);return;}
        j->ge_used=0;memset(j->ge_slots,0xff,sizeof j->ge_slots);
    }
    /* Ticker artwork is repaired by grind_signs_mark_depth at load. A bank
       with an unfamiliar cel-split material keeps its original renderer. */
    if(j->light_mode==2 || j->draw_count>=j->draw_capacity ||
       b->n_vert>j->vertex_capacity-j->vertex_count){grind_finish_entry(j,e,0);return;}
    if(j->light_mode){
        float rgb[3];
        for(unsigned k=0;k<3;k++)rgb[k]=((j->normal.color[0]>>(16-k*8))&255)/255.f;
        source_normal_palette_begin(&j->normal_palette,rgb,j->normal.ambient);
    }
    j->raw=j->mask || j->cached ? j->vertex_capacity-b->n_vert:j->vertex_count;
    j->stream_start=j->vertex_count;j->index=j->vertex=0;
    if(j->cached)for(unsigned k=0;k<3;k++){j->batch_low[k]=INFINITY;j->batch_high[k]=-INFINITY;}
#if JGR_GRIND_PIECE_REUSE
    j->cache_owner=j->cache && !j->cached && !j->ge_candidate && e->placement<31 ? grind_piece_owner(e->bank,ch,b):-1;
    if(j->cache_owner>=0 && grind_piece_read(j->cache,e->placement,b,
            j->matrices[e->first_matrix+j->cache_owner],j->light_mode ? &j->normal:NULL,j->vertices+j->raw))
        {j->vertex=b->n_vert;j->cache_owner=-1;}
#else
    (void)ch;
#endif
    j->phase=GRIND_VERTICES;
}

static void grind_select_batch(GrindRenderJob *j,GrindRenderEntry *e,const JgcChar *ch)
{
    if(j->bone==ch->nbones){grind_finish_entry(j,e,1);return;}
    const Chars *c=e->bank;const JgcBone *bone=c->bones+ch->bone0+j->bone;
    if(j->part==bone->nbatch || (j->bone<16 && (e->hidden_meshes&(1u<<j->bone)))){
        j->bone++;j->part=0;return;
    }
    j->batch=bone->batch0+j->part++;
    const JgcBatch *b=c->batch+j->batch;
    j->cached=!!(e->cached_passes&(1u<<(b->flags&1)));
    if(j->actor_outside && !j->cached)return;
    j->mask=0;j->owner_bits[0]=j->owner_bits[1]=0;
    j->classify_owners=!j->cached && grind_clip_planes(j,e);
    j->ge_candidate=j->ge_precision && !j->cached && b->n_vert && !(b->flags&2048) &&
                    ((b->flags&8) || !(b->flags&0x3000));
    j->all=j->classify_owners ? 63:0;
    if(j->classify_owners || j->ge_candidate){
        j->index=0;j->phase=GRIND_OWNERS;
    }else grind_begin_vertices(j,e,ch,b);
}

static unsigned grind_owners(GrindRenderJob *j,GrindRenderEntry *e,const JgcChar *ch,
                             const JgcBatch *b,unsigned budget)
{
    const Chars *c=e->bank;unsigned first=0,count=b->n_vert;
    const unsigned short *owners=NULL;
    if(c->batch_owner_offsets){
        first=c->batch_owner_offsets[j->batch];count=c->batch_owner_offsets[j->batch+1]-first;
        owners=(const unsigned short *)(c->batch_owner_offsets+c->h->n_batches+1)+first;
    }
    const unsigned char *src=chars_batch_vertices(c,b);
    unsigned used=0;
    while(j->index<count && used<budget){
        unsigned short owner;
        if(owners)owner=owners[j->index];else memcpy(&owner,src+j->index*40+24,2);
        if(owner>=ch->nbones)owner=0;
        if(j->classify_owners){j->mask|=j->cross[owner];j->all&=j->outside[owner];}
        if(j->ge_candidate)j->owner_bits[owner>>5]|=1u<<(owner&31);
        used++;j->index++;
    }
    if(j->index==count)grind_begin_vertices(j,e,ch,b);
    return used;
}

static void grind_skin_vertex(GrindRenderJob *j,const GrindRenderEntry *e,const JgcChar *ch,const JgcBatch *b)
{
    unsigned i=j->vertex++;
    const unsigned char *src=chars_batch_vertices(e->bank,b)+i*40;
    PropMeVertex v;memcpy(&v,src,sizeof v);
    unsigned short owner,flags;memcpy(&owner,src+24,2);memcpy(&flags,src+26,2);
    if(owner>=ch->nbones)owner=0;
    const float *m=j->matrices[e->first_matrix+owner];
    if(j->ge_candidate){
        /* Preserve the original weighted GE input including slot order. The
           palette and packed source vertices stay pinned in this frame arena
           together for both the original view and any held render packet. */
        unsigned char *palette=(unsigned char *)(j->vertices+j->stream_start);
        unsigned slot=j->ge_slots[owner];
        if(slot==0xff){
            slot=j->ge_used++;j->ge_slots[owner]=slot;
            memcpy(palette+slot*64,m,64);
        }
        unsigned weights=(j->ge_candidate+3u)&~3u;
        unsigned char *out=palette+j->ge_candidate*64+i*(weights+sizeof v);
        memset(out,0,weights);out[slot]=128;
        memcpy(out+weights,&v,sizeof v);
        return;
    }
    if(j->light_mode && (flags&1)){
        float normal[3],local[3];memcpy(normal,src+28,sizeof normal);
        source_local_light(local,j->local,j->valid,owner,m,j->direction);
        v.color=source_light_normal_colour_cached(v.color,&j->normal_palette,local,normal,j->normal.diffuse);
    }
    if(b->flags&2048){
        float normal[3],world[3];memcpy(normal,src+28,sizeof normal);
        for(unsigned r=0;r<3;r++)world[r]=m[r*4]*normal[0]+m[r*4+1]*normal[1]+m[r*4+2]*normal[2];
        float nx=j->view[0]*world[0]+j->view[1]*world[1]+j->view[2]*world[2];
        float ny=j->view[4]*world[0]+j->view[5]*world[1]+j->view[6]*world[2];
        v.u=.5f*nx+.5f;v.v=-.5f*ny+.5f;
    }
    float x=v.x,y=v.y,z=v.z;
    v.x=m[0]*x+m[1]*y+m[2]*z+m[3];
    v.y=m[4]*x+m[5]*y+m[6]*z+m[7];
    v.z=m[8]*x+m[9]*y+m[10]*z+m[11];
    j->vertices[j->raw+i]=v;
    if(j->cached){
        const float xyz[3]={v.x,v.y,v.z};
        for(unsigned k=0;k<3;k++){
            if(!isfinite(xyz[k])){j->batch_low[0]=NAN;break;}
            if(xyz[k]<j->batch_low[k])j->batch_low[k]=xyz[k];
            if(xyz[k]>j->batch_high[k])j->batch_high[k]=xyz[k];
        }
    }
}

static void grind_finish_batch(GrindRenderJob *j,const GrindRenderEntry *e,const JgcBatch *b)
{
    GrindRenderBatch *draw=j->draws+j->draw_count++;
    draw->batch=j->batch;draw->first_vertex=j->stream_start;
    draw->clipped=!!j->mask;
    draw->ge_skin=j->ge_candidate; /* palette count for the original GE vertex format */
    draw->indices=j->mask ? NULL:chars_batch_indices(e->bank,b);
    if(j->mask)draw->count=j->vertex_count-j->stream_start;
    else{draw->count=b->n_idx;j->vertex_count+=j->ge_candidate ? j->ge_units:b->n_vert;}
    j->phase=GRIND_SELECT;
}

static void grind_finish_raw(GrindRenderJob *j,GrindRenderEntry *e,const JgcBatch *b)
{
#if JGR_GRIND_PIECE_REUSE
    if(j->cache_owner>=0)grind_piece_store(j->cache,e->placement,b,j->matrices[e->first_matrix+j->cache_owner],
                                          j->light_mode ? &j->normal:NULL,j->vertices+j->raw);
#endif
    if(j->cached){
        material_bound_codes(j->batch_low,j->batch_high,grind_clip_planes(j,e),&j->mask,&j->all);
        if(j->all){j->phase=GRIND_SELECT;return;}
    }
    j->index=0;
    j->classified=j->mask && b->n_idx>b->n_vert && b->n_vert<=sizeof j->clip_codes;
    if(j->classified)j->phase=GRIND_CLASSIFY;
    else if(j->mask)j->phase=GRIND_TRIANGLES;
    else if(j->cached && j->raw!=j->stream_start)j->phase=GRIND_MOVE;
    else grind_finish_batch(j,e,b);
}

/* Classify shared vertices once with the same ordered plane equation as the
   CPU material path. After a cut, every remaining plane must still run as
   rounding of an intersection may differ from both source endpoints. */
static void grind_classify_vertex(GrindRenderJob *j,const GrindRenderEntry *e)
{
    const PropMeVertex *v=j->vertices+j->raw+j->index;
    const float (*planes)[4]=grind_clip_planes(j,e);
    unsigned code=0;
    for(unsigned mask=j->mask;mask;mask&=mask-1){
        unsigned bit=mask&-mask;
        const float *q=planes[__builtin_ctz(bit)];
        float d=q[0]*v->x+q[1]*v->y+q[2]*v->z+q[3];
        if(!isfinite(d)){code=64;break;}
        if(d<0)code|=bit;
    }
    j->clip_codes[j->index++]=code;
}

static unsigned grind_clip_triangle(GrindRenderJob *j,GrindRenderEntry *e,const JgcBatch *b)
{
    const unsigned short *idx=chars_batch_indices(e->bank,b)+j->index;
    unsigned mask=j->mask;
    if(idx[0]>=b->n_vert || idx[1]>=b->n_vert || idx[2]>=b->n_vert){
        grind_finish_entry(j,e,0);return 1;
    }
    j->index+=3;
    if(j->classified){
        unsigned a=j->clip_codes[idx[0]],bcode=j->clip_codes[idx[1]],c=j->clip_codes[idx[2]];
        unsigned any=a|bcode|c,first=any&-any;
        if(!(any&64u)){
            if(a&bcode&c&first)return 2;
            if(!any){
                if(3>j->raw-j->vertex_count){grind_finish_entry(j,e,0);return 1;}
                for(unsigned k=0;k<3;k++)j->vertices[j->vertex_count++]=j->vertices[j->raw+idx[k]];
                return 3;
            }
            mask&=~(first-1u);
        }
    }
    JgsVert tri[3],out[27];unsigned vectors=0;
    for(unsigned k=0;k<3;k++)memcpy(tri+k,j->vertices+j->raw+idx[k],sizeof *tri);
    unsigned n=skyclip_triangle_masked_inner(tri,grind_clip_planes(j,e),mask,out,&vectors);
    if(n>j->raw-j->vertex_count){grind_finish_entry(j,e,0);return 12;}
    memcpy(j->vertices+j->vertex_count,out,n*sizeof *out);
    j->vertex_count+=n;return 12;
}

/* Pose sampling, skinning, owner classification and polygon cuts all yield
   to the same audio worker. Count metadata transitions too so a completely
   culled view cannot monopolize a service interval. */
int grind_render_step(GrindRenderJob *j)
{
    unsigned work=0;
    while(j->next<j->count && work<32){
        GrindRenderEntry *e=j->entries+j->next;
        if(j->phase==GRIND_ENTRY){
            if(!j->next && j->widen_sides){
                grind_retained_side_planes(j->retained_clip,j->planes);
                work+=8;
            }
            grind_begin_entry(j,e);work+=4;continue;
        }
        const JgcChar *ch=e->bank->chars+e->model;
        if(j->phase==GRIND_POSE){
            if(j->bone<ch->nbones){grind_pose_bone(j,e,ch);work+=8;continue;}
            if(e->placement>=31 && e->bounds && j->has_planes){
                /* The cabin moves through a much larger fixed travel envelope.
                   Keep its original exact six-bone current-pose gate. */
                CharBindBound cabin;
                grind_lift_world_box(ch,e->bounds,j->matrices,&cabin);
                if(cabin.valid)for(unsigned i=0;i<6;i++){
                    int outside=material_bound_plane_outside(&cabin,j->planes[i]);
                    if(outside<0)break;
                    if(outside){j->actor_outside=1;break;}
                }
            }
            j->actor_outside|=grind_pose_outside(j);
            if(j->actor_outside && !e->cached_passes)grind_finish_entry(j,e,1);
            else{j->bone=j->part=0;j->phase=GRIND_SELECT;}
            work++;continue;
        }
        if(j->phase==GRIND_SELECT){grind_select_batch(j,e,ch);work+=2;continue;}
        const JgcBatch *b=e->bank->batch+j->batch;
        switch(j->phase){
        case GRIND_OWNERS:
            work+=1+grind_owners(j,e,ch,b,32-work);
            break;
        case GRIND_VERTICES:
            while(j->vertex<b->n_vert && work<32){grind_skin_vertex(j,e,ch,b);work++;}
            if(j->vertex==b->n_vert){grind_finish_raw(j,e,b);work++;}
            break;
        case GRIND_MOVE:{
            unsigned n=b->n_vert-j->index;
            if(n>32-work)n=32-work;
            memmove(j->vertices+j->stream_start+j->index,j->vertices+j->raw+j->index,n*sizeof *j->vertices);
            j->index+=n;work+=n+1;
            if(j->index==b->n_vert)grind_finish_batch(j,e,b);
            break;
        }
        case GRIND_CLASSIFY:
            while(j->index<b->n_vert && work<32){grind_classify_vertex(j,e);work+=2;}
            if(j->index==b->n_vert){j->index=0;j->phase=GRIND_TRIANGLES;}
            break;
        case GRIND_TRIANGLES:
            if(j->index+2<b->n_idx)work+=grind_clip_triangle(j,e,b);
            else{grind_finish_batch(j,e,b);work++;}
            break;
        default:
            grind_finish_entry(j,e,0);work++;break;
        }
    }
    return j->next==j->count;
}
