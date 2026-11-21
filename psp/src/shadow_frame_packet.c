#include "shadow_frame_packet.h"
#include <stddef.h>

enum { PACKET_MIXED, PACKET_INSIDE, PACKET_OUTSIDE, PACKET_DIRECT_CITY };

void shadow_packet_begin(ShadowPacketBuilder *b,ShadowFramePackets *out,const float projection[16])
{
    memset(out,0,offsetof(ShadowFramePackets,range));
    out->max_ranges=SHADOW_FRAME_PACKETS;out->max_vertices=SHADOW_FRAME_VERTICES;out->max_indices=SHADOW_FRAME_INDICES;
    b->count=b->position=b->sector=b->separate_pieces=b->dense_city_indices=0;
    b->previous_group=~0u;b->closed_city=0;
    shadow_clip_frame_setup(&b->clip,projection);
}

void shadow_packet_source(ShadowPacketBuilder *b,ShadowFramePackets *out,unsigned actor,unsigned group,
                          int continuation,const float (*v)[3],unsigned nv,const uint16_t *indices,unsigned ni)
{
    if(nv>SHADOW_CITY_MAX_VERTICES || ni>sizeof b->indices/sizeof *b->indices || ni%3 || b->count) {
        out->overflow=1;
        return;
    }
    if(!continuation) {
        unsigned outside=63,any=0;
        float low[3]={FLT_MAX,FLT_MAX,FLT_MAX},high[3]={-FLT_MAX,-FLT_MAX,-FLT_MAX};
        for(unsigned i=0;i<nv;i++) {
            b->codes[i]=(unsigned char)shadow_clip_code(&b->clip,v[i]);
            outside&=b->codes[i];any|=b->codes[i];
            for(unsigned k=0;k<3;k++){
                if(v[i][k]<low[k])low[k]=v[i][k];
                if(v[i][k]>high[k])high[k]=v[i][k];
            }
        }
        b->clip_state=outside ? PACKET_OUTSIDE : any ? PACKET_MIXED : PACKET_INSIDE;
        if(!outside) {
            /* Every vertex of a dense, fully inside city model will be
               submitted. Reserve the complete model only if all its slices
               fit. Tight budgets keep the original first-use remapping. */
            if(!actor && ni && b->clip_state==PACKET_INSIDE && b->dense_city_indices &&
               nv<=out->max_vertices-out->nv && b->dense_city_indices<=out->max_indices-out->ni) {
                b->clip_state=PACKET_DIRECT_CITY;
                b->city_vertex_base=out->nv-out->city_vertices;
                memcpy(out->vertices+out->nv,v,nv*sizeof *v);out->nv+=nv;
            } else {
                memset(b->remap,0xff,nv*sizeof *b->remap);
                memcpy(b->vertices,v,nv*sizeof *v);
            }
            for(unsigned k=0;k<3;k++) {
                /* A far crossing can emit a fan to this anchor outside the
                   input box. Every other clip vertex is on a polygon edge. */
                if(any&32) {
                    if(b->clip.far_center[k]<low[k])low[k]=b->clip.far_center[k];
                    if(b->clip.far_center[k]>high[k])high[k]=b->clip.far_center[k];
                }
                if(!(low[k]>=-32766.f && high[k]<=32766.f)) {
                    memset(b->box,0,sizeof b->box);break;
                }
                b->box[0][k]=(int)low[k]-1;b->box[1][k]=(int)high[k]+1;
            }
        }
    }
    if(b->clip_state==PACKET_OUTSIDE || !ni)return;
    b->group=group;b->actor=actor;b->continuation=continuation;
    b->first=out->ni;b->position=0;b->count=ni;
    if(b->clip_state==PACKET_DIRECT_CITY)b->city_indices=indices;
    else memcpy(b->indices,indices,ni*sizeof *indices);
}
static void append_boundary(void *context,const float triangle[3][3])
{
    ShadowFramePackets *out=context;
    if(out->nv+3>out->max_vertices || out->ni+3>out->max_indices) {
        out->overflow=1;
        return;
    }
    memcpy(out->vertices+out->nv,triangle,3*sizeof *triangle);
    for(unsigned i=0;i<3;i++)out->indices[out->ni++]=(uint16_t)(out->nv++-out->city_vertices);
    out->clipped++;
}
static inline void append_indices(ShadowPacketBuilder *b,ShadowFramePackets *out,
                                  const uint16_t *indices,unsigned count,int check_vertices)
{
    for(unsigned k=0;k<count;k++) {
        unsigned source=indices[k];
        if(b->remap[source]==UINT16_MAX) {
            if(check_vertices && out->nv==out->max_vertices){out->overflow=1;return;}
            b->remap[source]=(uint16_t)(out->nv-out->city_vertices);
            memcpy(out->vertices[out->nv++],b->vertices[source],sizeof *b->vertices);
        }
        out->indices[out->ni++]=b->remap[source];
    }
}
static void finish_source(ShadowPacketBuilder *b,ShadowFramePackets *out)
{
    unsigned n=out->ni-b->first;
    if(!n)return;
    /* Preserve a whole city placement across worker slices. Actor pieces
       can share face passes while the stencil's 128 starting value cannot
       saturate under any coverage or depth pattern. */
    int same=out->count && b->group==b->previous_group;
    if(same && (b->continuation || (b->actor && !b->separate_pieces && out->ni/3<=127))) {
        ShadowFrameRange *previous=out->range+out->count-1;
        previous->count+=n;
        if(previous->box[0][0]<previous->box[1][0]) {
            if(b->box[0][0]>=b->box[1][0])memset(previous->box,0,sizeof previous->box);
            else for(unsigned k=0;k<3;k++) {
                if(b->box[0][k]<previous->box[0][k])previous->box[0][k]=b->box[0][k];
                if(b->box[1][k]>previous->box[1][k])previous->box[1][k]=b->box[1][k];
            }
        }
        if(b->actor)out->range[out->count-1].pieces++;
    }else {
        if(out->count==out->max_ranges){out->overflow=1;return;}
        unsigned caster=0;
        if(b->actor) {
            unsigned slot=b->group-SHADOW_CITY_MAX_PLACEMENTS;
            if(slot>=SHADOW_FRAME_ACTORS){out->overflow=1;return;}
            caster=slot+1u;out->actor_mask|=1u<<slot;
        }
        ShadowFrameRange *r=&out->range[out->count++];
        *r=(ShadowFrameRange){.first=b->first-out->city_indices,.count=n,.caster=caster,.pieces=1};
        r->closed=!b->actor && b->closed_city && (b->clip_state==PACKET_DIRECT_CITY || b->clip_state==PACKET_INSIDE);
        memcpy(r->box,b->box,sizeof r->box);
        if(!b->actor) {
            r->sector=(unsigned char)b->sector;r->placement=(uint16_t)b->group;
            out->city_packets++;
        }
    }
    if(b->actor)out->actor_meshes++;
    else if(!same)out->city_meshes++;
    b->previous_group=b->group;
}
void shadow_packet_step(ShadowPacketBuilder *b,ShadowFramePackets *out)
{
    /* A crossing can fan into several triangles. Keep those slices at
       sixteen. A fully inside city mesh only remaps and copies indices,
       so one bounded slice can cover thirty-two triangles. */
    unsigned slice=!b->actor && (b->clip_state==PACKET_INSIDE || b->clip_state==PACKET_DIRECT_CITY) ? 96:48;
    unsigned end=b->position+slice;
    if(end>b->count)end=b->count;
    /* All vertices of an inside piece passed the same six clip planes. A
       slice needs at most one new vertex per index. Preserve first-use
       remapping and the usual per-triangle overflow path near capacity. */
    unsigned n=end-b->position;
    if(b->clip_state==PACKET_DIRECT_CITY && !out->overflow) {
        const uint16_t *source=b->city_indices+b->position;
        uint16_t *destination=out->indices+out->ni;
        for(unsigned k=0;k<n;k++)destination[k]=source[k]+b->city_vertex_base;
        out->ni+=n;b->position=end;
    } else if(b->clip_state==PACKET_INSIDE && !out->overflow &&
       out->ni+n<=out->max_indices && out->nv+n<=out->max_vertices) {
        append_indices(b,out,b->indices+b->position,n,0);
        b->position=end;
    }
    while(b->position<end && !out->overflow) {
        const uint16_t *ix=b->indices+b->position;
        unsigned codes[3]={b->codes[ix[0]],b->codes[ix[1]],b->codes[ix[2]]};
        unsigned any=codes[0]|codes[1]|codes[2],all=codes[0]&codes[1]&codes[2];
        if(!any) {
            if(out->ni+3>out->max_indices)out->overflow=1;
            else append_indices(b,out,ix,3,1);
        }
        else if(!all || ((any&32) && !(all&32))) {
            float triangle[3][3];
            for(unsigned k=0;k<3;k++)memcpy(triangle[k],b->vertices[ix[k]],sizeof *triangle);
            shadow_clip_triangle_codes(&b->clip,triangle,codes,append_boundary,out);
        }
        b->position+=3;
    }
    if(b->position==b->count) {
        if(!out->overflow)finish_source(b,out);
        b->count=0;
    }
}
