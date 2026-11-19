#include "shadow_frame_packet.h"
#include <stddef.h>

void shadow_packet_begin(ShadowPacketBuilder *b,ShadowFramePackets *out,const float projection[16])
{
    memset(out,0,offsetof(ShadowFramePackets,range));
    out->max_ranges=SHADOW_FRAME_PACKETS;out->max_vertices=SHADOW_FRAME_VERTICES;out->max_indices=SHADOW_FRAME_INDICES;
    b->count=b->position=b->sector=b->separate_pieces=0;
    b->previous_group=~0u;
    shadow_clip_setup(&b->clip,projection);
    /* Reused volume geometry moves with the camera and may also follow a
       skater. A cap right on the GE far plane can be lost on its next
       draw, opening the volume and corrupting the signed stencil count.
       Reserve the outer eighth of the shadow depth range for that motion.
       World/receiver projection and the shared depth buffer stay original. */
    b->clip.p[5][3]*=.875f;
    b->clip.far_center[2]*=.875f;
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
            b->remap[i]=UINT16_MAX;
            b->codes[i]=(unsigned char)shadow_clip_code(&b->clip,v[i]);
            outside&=b->codes[i];any|=b->codes[i];
            for(unsigned k=0;k<3;k++){
                if(v[i][k]<low[k])low[k]=v[i][k];
                if(v[i][k]>high[k])high[k]=v[i][k];
            }
        }
        b->all_outside=outside!=0;
        if(!outside) {
            memcpy(b->vertices,v,nv*sizeof *v);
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
    if(b->all_outside || !ni)return;
    b->group=group;b->actor=actor;b->continuation=continuation;
    b->first=out->ni;b->position=0;b->count=ni;
    memcpy(b->indices,indices,ni*sizeof *indices);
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
static void append_interior(ShadowPacketBuilder *b,ShadowFramePackets *out,const uint16_t *indices)
{
    if(out->ni+3>out->max_indices){out->overflow=1;return;}
    for(unsigned k=0;k<3;k++) {
        unsigned source=indices[k];
        if(b->remap[source]==UINT16_MAX) {
            if(out->nv==out->max_vertices){out->overflow=1;return;}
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
        memcpy(r->box,b->box,sizeof r->box);
        if(!b->actor)r->sector=(unsigned char)b->sector;
        if(!b->actor)out->city_packets++;
    }
    if(b->actor)out->actor_meshes++;
    else if(!same)out->city_meshes++;
    b->previous_group=b->group;
}
void shadow_packet_step(ShadowPacketBuilder *b,ShadowFramePackets *out)
{
    /* A near/far crossing can fan into several triangles. Return to the
       audio dispatcher after at most sixteen source triangles. */
    unsigned end=b->position+48;
    if(end>b->count)end=b->count;
    while(b->position<end && !out->overflow) {
        const uint16_t *ix=b->indices+b->position;
        unsigned codes[3]={b->codes[ix[0]],b->codes[ix[1]],b->codes[ix[2]]};
        unsigned any=codes[0]|codes[1]|codes[2],all=codes[0]&codes[1]&codes[2];
        if(!any)append_interior(b,out,ix);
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
