/* Grind Square PLAY lighting. Both palette copies have identical skinned
   positions and UVs. On opaque bodies, vertex alpha carries signed light
   to the GE alpha test. A face crossing the boundary uses both copies. */
#if CHAR_GE_SKINNING
typedef struct {
    unsigned color[2], index_count, use_alpha_edge;
    unsigned submitted_frame;
    float pulse_offset[3];
    unsigned char data[];
} GrindBodyGeometry;

static unsigned grind_body_failed_frame;

static int grind_body_prepare(GePacket *slot, Chars *c, const JgcChar *ch,
    const JgcBatch *b, const CharLight *light)
{
    unsigned char map[CHAR_RENDER_MAX_BONES];
    const unsigned char *source=chars_batch_vertices(c,b);
    GePacket packet={.bank=c,.batch=b,.flags=GE_PACKET_GRIND_BODY,
        .nbones=ch->nbones,.light_actor=grind_body_actor};
    const PlayerLightVertex *lighting=c->lighting+b->vert_off;
    /* Transparent textures and vertex alpha need their original alpha test.
       They can still use GE skinning and one palette choice per face. */
    int use_alpha_edge=!(b->flags&1) && ((b->flags&4) ||
        (b->tex<c->h->n_tex && !(c->tex[b->tex].flags&1)));
    memset(map,255,sizeof map);
    for(unsigned i=0;i<b->n_vert;i++) {
        const SkinVert *v=(const SkinVert *)(source+i*c->vert_stride);
        if((lighting[i].material>>24)!=255)use_alpha_edge=0;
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
    g->submitted_frame=0;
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
        owners[i]=owner;
        for(unsigned side=0;side<2;side++) {
            unsigned char *dst=g->data+(side*b->n_vert+i)*stride;
            memset(dst,0,weights);dst[owner]=128;
            DrawVert out={v->u,v->v,source_cel_colour(lighting[i].material,side,rgb,NULL,&colors),v->x,v->y,v->z};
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

static void grind_body_sample(const GePacket *p,const JgcBatch *b,const PlayerLightVertex *lighting,
    const CharLight *light,float mats[][16],const unsigned char *owners,const unsigned short *source,
    unsigned short *out)
{
    float local[8][3];
    for(unsigned j=0;j<p->count;j++) {
        const float *m=mats[p->bones[j]],*direction=light->direction;
        for(unsigned k=0;k<3;k++)local[j][k]=-light->diffuse*
            (m[k]*direction[0]+m[4+k]*direction[1]+m[8+k]*direction[2]);
    }
    float bound=0.f;
    for(unsigned i=0;i<b->n_vert;i++) {
        const float *d=local[owners[i]],*n=lighting[i].normal;
        float v=(lighting[i].flags&0x100) ?
            d[0]*n[0]+d[1]*n[1]+d[2]*n[2]+light->ambient:1.f;
        cpu_cel_values[i]=v;
        if(fabsf(v)>bound)bound=fabsf(v);
    }
    GrindBodyGeometry *g=p->vertices;
    unsigned weights=(p->count+3)&~3u,stride=weights+sizeof(DrawVert);
    if(!g->use_alpha_edge) {
        for(unsigned i=0;i<b->n_idx;i+=3) {
            unsigned a=source[i],b1=source[i+1],c=source[i+2];
            unsigned side=cpu_cel_values[a]+cpu_cel_values[b1]+cpu_cel_values[c]>0.f;
            unsigned offset=side*b->n_vert;
            out[i]=a+offset;out[i+1]=b1+offset;out[i+2]=c+offset;
        }
        g->index_count=b->n_idx;
#ifdef __PSP__
        sceKernelDcacheWritebackRange(out,(b->n_idx*2+63)&~63u);
#endif
        return;
    }
    /* Encode opposite signed intensities around the GE threshold. At a
       quantized tie both sides can cover the edge. Emit the lit side last. */
    float scale=bound>0.f ? 127.f/bound:0.f;
    unsigned char *alpha=g->data+weights+offsetof(DrawVert,color)+3;
    for(unsigned i=0;i<b->n_vert;i++,alpha+=stride){
        unsigned intensity=(unsigned)(128.f+cpu_cel_values[i]*scale);
        if(intensity<1)intensity=1;
        if(intensity==128 && !(cpu_cel_values[i]>0.f))intensity=127;
        alpha[0]=(unsigned char)(256-intensity);
        alpha[b->n_vert*stride]=(unsigned char)intensity;
    }
    unsigned count=0;
    for(unsigned i=0;i<b->n_idx;i+=3) {
        unsigned a=source[i],bidx=source[i+1],c=source[i+2];
        unsigned bright=(cpu_cel_values[a]>0)+(cpu_cel_values[bidx]>0)+(cpu_cel_values[c]>0);
        if(bright!=3){out[count++]=a;out[count++]=bidx;out[count++]=c;}
        if(bright!=0){out[count++]=a+b->n_vert;out[count++]=bidx+b->n_vert;out[count++]=c+b->n_vert;}
    }
    g->index_count=count;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(g,(unsigned char *)(out+count)-(unsigned char *)g);
#endif
}

/* Flash strength changes each logic tick. Keep its RGB update independent of
   the half-rate normal sample, including on pickup recovery and pulse exit. */
static int grind_body_pulse(GrindBodyGeometry *g,const JgcBatch *b,
    const PlayerLightVertex *lighting,unsigned weights,unsigned stride)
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
        unsigned material=lighting[0].material,color=source_light_colour_offset(material,rgb,1.f,offset);
        for(unsigned i=0;i<b->n_vert;i++) {
            if(lighting[i].material!=material) {
                material=lighting[i].material;color=source_light_colour_offset(material,rgb,1.f,offset);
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
    if(!grind_body_actor || !source_lighting_enabled || !scene_light[1] || !c->lighting ||
       !b->n_vert || !b->n_idx || (b->flags&(8|2048)) || material_planes || background_planes ||
       fade_active || !player_mesh_scope || !player_mesh_enabled || hud_normal_light ||
       hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f ||
       b->n_vert>CHAR_CPU_SKIN_VERTICES || b->n_idx%3)return 0;
    const PlayerLightVertex *lighting=c->lighting+b->vert_off;
    if((lighting->flags&3)!=2)return 0;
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
        if(!grind_body_prepare(p,c,ch,b,light))return 0;
    }
    memset(ge_packet_pinned+p->page,1,p->pages);
    GrindBodyGeometry *g=p->vertices;
    unsigned weights=(p->count+3)&~3u,stride=weights+sizeof(DrawVert);
    if(!grind_body_pulse(g,b,lighting,weights,stride))return 0;
    unsigned char *owners=g->data+2*b->n_vert*stride;
    unsigned short *indices=(unsigned short *)(((uintptr_t)(owners+b->n_vert)+63)&~(uintptr_t)63);
    /* gfx_prepare_frame fenced the previous GE list. Within the current
       list the actor has its own packet and its sample is immutable. */
    if(!p->light_frame || render_frame_serial-p->light_frame>=2) {
        grind_body_sample(p,b,lighting,light,mats,owners,chars_batch_indices(c,b),indices);
        p->light_frame=render_frame_serial;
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
