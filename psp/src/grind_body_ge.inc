/* PLAY lighting. Both palette copies have identical skinned
   positions and UVs. On opaque bodies, vertex alpha carries signed light
   to the GE alpha test. A face crossing the boundary uses both copies:
   the dark one whole, then the bright one over it where its alpha passes.
   The same vertices give the same depth, and the depth test lets an equal
   depth through, so the bright part lands exactly where two tested copies
   would have put it, with one alpha byte a vertex to write instead of two.
   A faded draw blends every pixel it writes, so there the dark copy
   carries the light as well and each pixel is written once. */
#if CHAR_GE_SKINNING
enum { BODY_DARK_UNSET, BODY_DARK_WHOLE, BODY_DARK_TESTED };
typedef struct {
    unsigned color[2], index_count, use_alpha_edge;
    unsigned submitted_frame;
    unsigned dark_alpha; /* what the dark copy's alpha holds: BODY_DARK_* */
    float pulse_offset[3];
    unsigned char data[];
} GrindBodyGeometry;

static unsigned grind_body_failed_frame;
/* The GE accepts eight bone slots. The remaining bits of the CPU owner byte
   record source-normal validity and the last sampled lighting side. */
enum { BODY_BONE_MASK=7, BODY_NO_NORMAL=8, BODY_BRIGHT=128 };

/* Both representations carry the original material, node-local normal and
   normal-valid bit. Compact PLAY banks keep this stream separate; dedicated
   rival and expression meshes carry it directly in each JGC3 vertex. */
typedef struct {
    const unsigned char *normal,*material,*valid;
    unsigned stride;
} BodyLightStream;
static BodyLightStream body_light_stream(const Chars *c,const JgcBatch *b,const PlayerLightVertex *v)
{
    if(v)return (BodyLightStream){(const unsigned char *)v->normal,(const unsigned char *)&v->material,
        (const unsigned char *)&v->flags+1,sizeof *v};
    const SkinVert *src=(const SkinVert *)chars_batch_vertices(c,b);
    return (BodyLightStream){(const unsigned char *)src+28,(const unsigned char *)&src->color,
        (const unsigned char *)&src->pad,40};
}
static unsigned body_material(BodyLightStream s,unsigned i)
{return *(const unsigned *)(s.material+i*s.stride);}


static int grind_body_prepare(GePacket *slot, Chars *c, const JgcChar *ch,
    const JgcBatch *b, const CharLight *light,BodyLightStream lighting)
{
    unsigned char map[CHAR_RENDER_MAX_BONES];
    const unsigned char *source=chars_batch_vertices(c,b);
    GePacket packet={.bank=c,.batch=b,.flags=GE_PACKET_GRIND_BODY,
        .nbones=ch->nbones,.light_actor=grind_body_actor};
    /* Transparent textures and vertex alpha need their original alpha test.
       They can still use GE skinning and one palette choice per face. */
    int use_alpha_edge=!(b->flags&1) && ((b->flags&4) ||
        (b->tex<c->h->n_tex && !(c->tex[b->tex].flags&1)));
    memset(map,255,sizeof map);
    for(unsigned i=0;i<b->n_vert;i++) {
        const SkinVert *v=(const SkinVert *)(source+i*c->vert_stride);
        if((body_material(lighting,i)>>24)!=255)use_alpha_edge=0;
        unsigned bone=v->bone<ch->nbones ? v->bone:0;
        if(map[bone]!=255)continue;
        if(packet.count==8) {
            /* The material cannot fit a GE palette. Remember this until
               this cache slot is needed by another mesh. */
            packet.count=0;*slot=packet;return 0;
        }
        map[bone]=packet.count;packet.bones[packet.count++]=bone;
    }
    unsigned weights=(packet.count+3)&~3u,stride=weights+sizeof(DrawVert);
    unsigned geometry_size=sizeof(GrindBodyGeometry)+2*b->n_vert*stride+b->n_vert;
    unsigned index_offset=(geometry_size+63)&~63u;
    unsigned size=index_offset+(use_alpha_edge ? 4u:2u)*b->n_idx,page,pages;
    GrindBodyGeometry *g=packet_memory(size,&page,&pages,slot);
    if(!g){grind_body_failed_frame=render_frame_serial;return 0;}
    g->submitted_frame=0;g->dark_alpha=BODY_DARK_UNSET;
    memset(g->pulse_offset,0,sizeof g->pulse_offset);
    g->use_alpha_edge=use_alpha_edge;
    float rgb[2][3];
    for(unsigned side=0;side<2;side++) {
        g->color[side]=light->color[side];
        for(unsigned j=0;j<3;j++)rgb[side][j]=((light->color[side]>>(16-j*8))&255)/255.f;
    }
    SourceCelPalette colors={0};
    unsigned char *owners=g->data+2*b->n_vert*stride;
    for(unsigned i=0;i<b->n_vert;i++) {
        const SkinVert *v=(const SkinVert *)(source+i*c->vert_stride);
        unsigned owner=map[v->bone<ch->nbones ? v->bone:0];
        owners[i]=owner | ((lighting.valid[i*lighting.stride]&1) ? 0:BODY_NO_NORMAL);
        for(unsigned side=0;side<2;side++) {
            unsigned char *dst=g->data+(side*b->n_vert+i)*stride;
            memset(dst,0,weights);dst[owner]=128;
            DrawVert out={v->u,v->v,source_cel_colour(body_material(lighting,i),side,rgb,NULL,&colors),v->x,v->y,v->z};
            memcpy(dst+weights,&out,sizeof out);
        }
    }
#ifdef __PSP__
    sceKernelDcacheWritebackRange(g,index_offset);
#endif
    packet.vertices=g;
    packet.page=page;packet.pages=pages;
    *slot=packet;
    return 1;
}

static void grind_body_sample(const GePacket *p,const JgcBatch *b,BodyLightStream lighting,
    const CharLight *light,float mats[][16],unsigned char *owners,const unsigned short *source,
    unsigned short *out,unsigned dark_alpha)
{
    float local[8][4];
    for(unsigned j=0;j<p->count;j++) {
        const float *m=mats[p->bones[j]],*direction=light->direction;
        for(unsigned k=0;k<3;k++)local[j][k]=-light->diffuse*
            (m[k]*direction[0]+m[4+k]*direction[1]+m[8+k]*direction[2]);
    }
    const unsigned vertices=b->n_vert,indices=b->n_idx;
    uint32_t largest=0;
    for(unsigned i=0;i<vertices;i++) {
        unsigned owner=owners[i];
        const float *d=local[owner&BODY_BONE_MASK],*n=(const float *)(lighting.normal+i*lighting.stride);
        float v=!(owner&BODY_NO_NORMAL) ?
            d[0]*n[0]+d[1]*n[1]+d[2]*n[2]+light->ambient:1.f;
        cpu_cel_values[i]=v;
        /* Positive IEEE-754 magnitudes have the same order as unsigned
           integers. Preserve the floating comparison's treatment of NaN. */
        uint32_t magnitude;
        memcpy(&magnitude,&v,sizeof magnitude);
        magnitude&=0x7fffffffu;
        if(magnitude<=0x7f800000u && magnitude>largest)largest=magnitude;
    }
    GrindBodyGeometry *g=p->vertices;
    unsigned weights=(p->count+3)&~3u,stride=weights+sizeof(DrawVert);
    if(!g->use_alpha_edge) {
        for(unsigned i=0;i<indices;i+=3) {
            unsigned a=source[i],b1=source[i+1],c=source[i+2];
            unsigned side=cpu_cel_values[a]+cpu_cel_values[b1]+cpu_cel_values[c]>0.f;
            unsigned offset=side*vertices;
            out[i]=a+offset;out[i+1]=b1+offset;out[i+2]=c+offset;
        }
        g->index_count=indices;
#ifdef __PSP__
        sceKernelDcacheWritebackRange(out,(indices*2+63)&~63u);
#endif
        return;
    }
    /* A tie belongs to the dark side unless the unquantized light is positive.
       After this adjustment the high bit of the alpha byte is the exact
       vertex classification used by the triangle loop. Keep it with the
       three-bit bone owner, so unchanged classifications can reuse indices. */
    float bound;
    memcpy(&bound,&largest,sizeof bound);
    float scale=bound>0.f ? 127.f/bound:0.f;
    unsigned char *alpha=g->data+weights+offsetof(DrawVert,color)+3;
    unsigned palette_bytes=vertices*stride;
    unsigned changed=!p->light_frame;
    /* The dark copy is written when it has to carry the light, and once
       when it goes back to passing whole. */
    unsigned tested=dark_alpha==BODY_DARK_TESTED,write_dark=tested || g->dark_alpha!=dark_alpha;
    g->dark_alpha=dark_alpha;
    for(unsigned i=0;i<vertices;i++,alpha+=stride){
        float light_value=cpu_cel_values[i];
        int intensity=(int)(128.f+light_value*scale);
        if(intensity<1)intensity=1;
        if(intensity==128 && !(light_value>0.f))intensity=127;
        if(write_dark)alpha[0]=(unsigned char)(tested ? 256-intensity:255);
        alpha[palette_bytes]=(unsigned char)intensity;
        unsigned previous=owners[i];
        owners[i]=(previous&~BODY_BRIGHT)|(intensity&BODY_BRIGHT);
        changed|=previous^owners[i];
    }
    if(changed){
        unsigned short *dst=out;
        for(unsigned i=0;i<indices;i+=3) {
            unsigned a=source[i],b1=source[i+1],c=source[i+2];
            unsigned x=owners[a],y=owners[b1],z=owners[c];
            if(!(x&y&z&BODY_BRIGHT)){*dst++=a;*dst++=b1;*dst++=c;}
            if((x|y|z)&BODY_BRIGHT){*dst++=a+vertices;*dst++=b1+vertices;*dst++=c+vertices;}
        }
        g->index_count=(unsigned)(dst-out);
    }
#ifdef __PSP__
    {
        unsigned char *first=write_dark ? g->data:g->data+palette_bytes;
        unsigned char *last=changed ? (unsigned char *)(out+g->index_count):g->data+2*palette_bytes;
        sceKernelDcacheWritebackRange(first,(unsigned)(last-first));
    }
#endif
}

/* A fade's first draw between two samples: the held light goes into the dark
   copy as well, each vertex the complement of its bright one, as a sample for
   a faded draw writes them. No light is taken anew. */
static void grind_body_fade_copy(GrindBodyGeometry *g,unsigned vertices,unsigned weights,unsigned stride)
{
    unsigned char *alpha=g->data+weights+offsetof(DrawVert,color)+3;
    unsigned palette_bytes=vertices*stride;
    for(unsigned i=0;i<vertices;i++,alpha+=stride)alpha[0]=(unsigned char)(256-alpha[palette_bytes]);
    g->dark_alpha=BODY_DARK_TESTED;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(g->data,palette_bytes);
#endif
}

/* Flash strength changes each logic tick. Keep its RGB update independent of
   the half-rate normal sample, including on pickup recovery and pulse exit. */
static int grind_body_pulse(GrindBodyGeometry *g,const JgcBatch *b,
    BodyLightStream lighting,unsigned weights,unsigned stride)
{
    if(recovery_active ? !memcmp(g->pulse_offset,recovery_offset,sizeof g->pulse_offset):
        g->pulse_offset[0]==0.f)return 1;
    /* The current list may still consume this actor's previous colour. */
    if(g->submitted_frame && g->submitted_frame==render_frame_serial)return 0;
    const float *offset=recovery_active ? recovery_offset:NULL;
    for(unsigned side=0;side<2;side++) {
        if(!(g->color[side]&0xffffffu))continue;
        float rgb[3];
        for(unsigned k=0;k<3;k++)rgb[k]=((g->color[side]>>(16-k*8))&255)/255.f;
        unsigned char *copy=g->data+side*b->n_vert*stride;
        unsigned material=body_material(lighting,0),color=source_light_colour_offset(material,rgb,1.f,offset);
        for(unsigned i=0;i<b->n_vert;i++) {
            if(body_material(lighting,i)!=material) {
                material=body_material(lighting,i);color=source_light_colour_offset(material,rgb,1.f,offset);
            }
            DrawVert *vertex=(DrawVert *)(copy+i*stride+weights);
            vertex->color=(vertex->color&0xff000000u)|(color&0xffffffu);
        }
#ifdef __PSP__
        sceKernelDcacheWritebackRange(copy,b->n_vert*stride);
#endif
    }
    if(offset)memcpy(g->pulse_offset,offset,sizeof g->pulse_offset);
    else memset(g->pulse_offset,0,sizeof g->pulse_offset);
    return 1;
}

static int grind_body_draw(Chars *c,const JgcChar *ch,const JgcBatch *b,float mats[][16],GePalette *palette)
{
    if(!grind_body_actor || !source_lighting_enabled || !scene_light[1] ||
       !b->n_vert || !b->n_idx || (b->flags&(8|2048)) || material_planes || background_planes ||
       !player_mesh_scope || !player_mesh_enabled || hud_normal_light ||
       hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f ||
       b->n_vert>CHAR_CPU_SKIN_VERTICES || b->n_idx%3)return 0;
    const PlayerLightVertex *retained=batch_lighting(c,b);
    unsigned mode=retained ? retained->flags&3:c->vert_stride==40 ? (b->flags>>12)&3:0;
    if(mode!=2 && !(event_actor_material && mode==1))return 0;
    BodyLightStream lighting=body_light_stream(c,b,retained);
    GePacket *p=packet_slot_type(c,b,ch->nbones,0,0,GE_PACKET_GRIND_BODY);
    if(!p)return 0;
    const CharLight *light=scene_light[1];
    int match=p->flags==GE_PACKET_GRIND_BODY && p->bank==c && p->batch==b &&
        p->nbones==ch->nbones && p->light_actor==grind_body_actor;
    if(match && !p->count)return 0;
    if(match) {
        const GrindBodyGeometry *g=p->vertices;
        match=g->color[0]==light->color[0] && g->color[1]==light->color[1];
    }
    if(!match) {
        /* The next GE fence releases page pins. Try again on the next frame. */
        if(grind_body_failed_frame==render_frame_serial)return 0;
        if(!grind_body_prepare(p,c,ch,b,light,lighting))return 0;
    }
    memset(ge_packet_pinned+p->page,1,p->pages);
    GrindBodyGeometry *g=p->vertices;
    unsigned weights=(p->count+3)&~3u,stride=weights+sizeof(DrawVert);
    if(!grind_body_pulse(g,b,lighting,weights,stride))return 0;
    unsigned char *owners=g->data+2*b->n_vert*stride;
    unsigned short *indices=(unsigned short *)(((uintptr_t)(owners+b->n_vert)+63)&~(uintptr_t)63);
    /* gfx_prepare_frame fenced the previous GE list. Within the current
       list the actor has its own packet and its sample is immutable. */
    unsigned dark_alpha=fade_active ? BODY_DARK_TESTED:BODY_DARK_WHOLE;
    if(!p->light_frame || render_frame_serial-p->light_frame>=2) {
        grind_body_sample(p,b,lighting,light,mats,owners,chars_batch_indices(c,b),indices,dark_alpha);
        p->light_frame=render_frame_serial;
    } else if(g->use_alpha_edge && dark_alpha==BODY_DARK_TESTED && g->dark_alpha!=BODY_DARK_TESTED) {
        /* An opaque draw of this frame may still be read from the list:
           leave the packet as that draw needs it. */
        if(g->submitted_frame==render_frame_serial)return 0;
        grind_body_fade_copy(g,b->n_vert,weights,stride);
    }
    if(palette->transformed){palette->valid=0;palette->transformed=0;}
    for(unsigned j=0;j<p->count;j++) {
        if((palette->valid&(1u<<j)) && palette->bone[j]==p->bones[j]){bone_reused++;continue;}
        palette->valid|=1u<<j;palette->bone[j]=p->bones[j];bone_uploads++;
        ge_submit_bone(j,mats[p->bones[j]]);
    }
    g->submitted_frame=render_frame_serial;
    if(g->use_alpha_edge) {
        sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGB);
        sceGuAlphaFunc(GU_GREATER,127,255);
    }
    unsigned format=VFMT|GU_WEIGHT_8BIT|GU_WEIGHTS(p->count);
    ge_submit_draw(GU_TRIANGLES,format,g->index_count,indices,g->data);
    if(g->use_alpha_edge) {
        sceGuAlphaFunc(GU_GREATER,0x20,255);
        sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
    }
    unsigned nidx=g->index_count;
    c->drawn_tris+=nidx/3;ge_skin_batches++;ge_skin_vertices+=b->n_vert;
    player_mesh_work[0]++;player_mesh_work[1]+=b->n_idx;player_mesh_work[2]+=nidx;
    return 1;
}
#endif
