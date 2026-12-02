/* Seek only the current mission's immutable models. The assembled
   JGC2 retains global model IDs, exact animation keys and full textures.
   This runs at level entry, never from a draw or an enemy-spawn callback. */
#ifndef JGR_ROSTER_ALLOC
#define JGR_ROSTER_ALLOC memalign
#endif
typedef struct {unsigned offset,bytes,map,count;} CharRosterEntry;
static int roster_read(SceUID fd,unsigned at,void *dst,unsigned bytes)
{
    if(sceIoLseek(fd,at,PSP_SEEK_SET)<0)return -3;
    return read_char_part(fd,dst,bytes);
}
static unsigned roster_align(unsigned n){return (n+63u)&~63u;}
static int roster_range(unsigned at,unsigned bytes,unsigned size)
{return at<=size && bytes<=size-at;}

/* JCR2 groups complete tables and key sequences by the models that use
   them. The directory is temporary. Only selected bytes enter the JGC2,
   with ordinary channel and key offsets for all existing pose samplers. */
typedef struct {unsigned global,local,file,bytes;} RosterSpan;
typedef struct {RosterSpan *spans;unsigned count,bytes;} RosterPool;

static int roster_pool_directory(SceUID fd,unsigned directory,unsigned length,
                                 unsigned long long mask,RosterPool pools[2])
{
    unsigned counts[2];
    if(directory<32+51*sizeof(CharRosterEntry) || (directory&3) ||
       !roster_range(directory,sizeof counts,length) || roster_read(fd,directory,counts,sizeof counts))return -4;
    directory+=sizeof counts;
    unsigned available=(length-directory)/16;
    if(counts[0]>available || counts[1]>available-counts[0])return -4;
    unsigned next_file=directory+16*(counts[0]+counts[1]);
    for(unsigned kind=0;kind<2;kind++) {
        RosterPool *pool=pools+kind;
        unsigned unit=kind ? 4:sizeof(JgcChan),global=0;
        if(counts[kind]>(length-next_file)/unit)return -4;
        if(counts[kind] && !(pool->spans=JGR_ROSTER_ALLOC(16,counts[kind]*sizeof(RosterSpan))))return -2;
        for(unsigned first=0;first<counts[kind];) {
            unsigned rows[32][4],n=counts[kind]-first;
            if(n>32)n=32;
            if(roster_read(fd,directory,rows,n*sizeof *rows))return -4;
            for(unsigned j=0;j<n;j++) {
                unsigned long long owners=rows[j][0]|((unsigned long long)rows[j][1]<<32);
                unsigned at=rows[j][2],bytes=rows[j][3];
                if(!owners || owners>>51 || !bytes || bytes%unit || (at&3) ||
                   at<next_file || !roster_range(at,bytes,length))return -4;
                if(owners&mask) {
                    pool->spans[pool->count++]=(RosterSpan){global,pool->bytes,at,bytes};
                    pool->bytes+=bytes;
                }
                next_file=at+bytes;global+=bytes;
            }
            first+=n;directory+=n*sizeof *rows;
        }
    }
    return 0;
}

/* A whole sequence or table must be inside one selected group. */
static int roster_pool_offset(const RosterPool *pool,unsigned global,unsigned count,
                              unsigned stride,unsigned *local)
{
    unsigned lo=0,hi=pool->count;
    while(lo<hi) {
        unsigned mid=lo+(hi-lo)/2;const RosterSpan *s=pool->spans+mid;
        if(global<s->global)hi=mid;
        else if(global-s->global>=s->bytes)lo=mid+1;
        else {
            unsigned within=global-s->global;
            if(count>(s->bytes-within)/stride)return 0;
            *local=s->local+within;return 1;
        }
    }
    return 0;
}

static int roster_load_pools(SceUID fd,Chars *c,const RosterPool pools[2],unsigned channels)
{
    for(unsigned kind=0;kind<2;kind++) {
        const RosterPool *pool=pools+kind;
        unsigned dest=kind ? c->h->off_keys:channels;
        for(unsigned i=0;i<pool->count;) {
            const RosterSpan *s=pool->spans+i++;
            unsigned bytes=s->bytes;
            /* Adjacent selected spans can use one Memory Stick seek. Keep
               the directory boundaries for validating complete sequences. */
            while(i<pool->count && pool->spans[i].file==s->file+bytes)
                bytes+=pool->spans[i++].bytes;
            if(roster_read(fd,s->file,chars_data(c,dest+s->local),bytes))return -4;
        }
    }
    /* Resolve each immutable table once, including tables shared by motions
       in different models. Offsets are relative to off_keys as in JGC2. */
    for(unsigned at=0;at<pools[0].bytes;at+=sizeof(JgcChan)) {
        unsigned *row=(unsigned *)chars_data(c,channels+at);
        for(unsigned kind=0;kind<3;kind++) {
            unsigned count=row[kind*2],*off=row+kind*2+1;
            if(!count) {if(*off)return -4;continue;}
            if((*off&3) || !roster_pool_offset(pools+1,*off,count,kind==1 ? 6:12,off))return -4;
        }
    }
    return 0;
}

int chars_load_roster(Chars *c,const char *path,unsigned long long mask)
{
    forget_packets(c);memset(c,0,sizeof *c);
    SceUID fd=sceIoOpen(path,PSP_O_RDONLY,0777);if(fd<0)return -1;
    unsigned top[8];CharRosterEntry entries[51];JgcHeader models[51],h={0};
    RosterPool pools[2]={0};
    SceOff length=sceIoLseek(fd,0,PSP_SEEK_END);int result=-4;
    if(length<32 || length>0x04000000 || roster_read(fd,0,top,sizeof top))goto failed;
    int shared=!memcmp(top,"JCR2",4);
    if((!shared && (memcmp(top,"JCR1",4) || top[7])) ||
       top[1]!=51 || top[2]!=(unsigned)length || top[4]<51 || top[4]>102 ||
       !top[3] || top[3]>100000 || top[6]!=1 || !mask || mask>>51 ||
       roster_read(fd,32,entries,sizeof entries))goto failed;
    if(shared) {
        result=roster_pool_directory(fd,top[7],(unsigned)length,mask,pools);
        if(result)goto failed;
        result=-4;
    }
    unsigned model_end=shared ? top[7]:(unsigned)length;
    unsigned channel_bytes=pools[0].bytes,key_bytes=pools[1].bytes,pixel_bytes=0,far_count=0;
    for(unsigned ci=0;ci<51;ci++)if(mask&(1ULL<<ci)) {
        CharRosterEntry *e=entries+ci;JgcHeader *m=models+ci;
        if(e->bytes<sizeof *m || !roster_range(e->offset,e->bytes,model_end) || e->count>4096 ||
           !roster_range(e->map,e->count*4,model_end) || roster_read(fd,e->offset,m,sizeof *m) ||
           memcmp(m->magic,"JGC2",4) || !char_layout_valid(m,e->bytes) || (m->n_chars!=1 && m->n_chars!=2) ||
           !m->n_bones || m->n_bones>64*m->n_chars || m->n_batches!=e->count || m->n_motions>256 ||
           m->n_verts>100000 || m->n_idx>1000000 || m->n_tex>64)goto failed;
        h.n_bones+=m->n_bones;h.n_batches+=m->n_batches;h.n_verts+=m->n_verts;
        h.n_idx+=m->n_idx;h.n_tex+=m->n_tex;h.n_motions+=m->n_motions;
        if(shared) {
            if(m->off_keys!=m->off_pix)goto failed;
        } else {
            channel_bytes+=m->off_keys-m->off_motions-m->n_motions*8;
            key_bytes+=m->off_pix-m->off_keys;
        }
        far_count+=m->n_chars==2;
        pixel_bytes+=roster_align(e->bytes-m->off_pix);
        if(h.n_bones>32767 || h.n_batches>4096 || h.n_verts>100000 || h.n_idx>1000000 ||
           h.n_tex>4096 || channel_bytes>0x400000 || key_bytes>0x1000000 || pixel_bytes>0x1000000)goto failed;
    }
    memcpy(h.magic,"JGC2",4);h.n_chars=51+far_count;h.off_chars=far_count ? roster_align(80+51*4):80;
    h.off_bones=roster_align(h.off_chars+h.n_chars*sizeof(JgcChar));
    h.off_batches=roster_align(h.off_bones+h.n_bones*sizeof(JgcBone));
    h.off_verts=roster_align(h.off_batches+h.n_batches*sizeof(JgcBatch));
    h.off_idx=roster_align(h.off_verts+h.n_verts*28);
    h.off_tex=roster_align(h.off_idx+h.n_idx*2);
    h.off_motions=roster_align(h.off_tex+h.n_tex*sizeof(JgcTex));
    h.off_keys=roster_align(h.off_motions+h.n_motions*8+channel_bytes);
    h.off_pix=roster_align(h.off_keys+key_bytes);
    unsigned size=h.off_pix+pixel_bytes;
    unsigned offsets[]={0,h.off_verts,h.off_idx,h.off_motions,h.off_pix,size};
    unsigned char *parts[5]={0};unsigned allocated=0;result=-2;
    for(unsigned pass=0;pass<5;pass++) {
        unsigned best=5;
        for(unsigned j=0;j<5;j++)if(!(allocated&(1u<<j)) &&
           (best==5 || offsets[j+1]-offsets[j]>offsets[best+1]-offsets[best]))best=j;
        allocated|=1u<<best;unsigned bytes=offsets[best+1]-offsets[best];
        if(!(parts[best]=JGR_ROSTER_ALLOC(64,roster_align(bytes ? bytes:64)))) {
            for(unsigned j=0;j<5;j++)free(parts[j]);
            goto failed;
        }
        memset(parts[best],0,bytes);
    }
    c->base=parts[0];c->vertex_data=parts[1];c->index_data=parts[2];c->motion_data=parts[3];c->texture_data=parts[4];
    memcpy(c->base,&h,sizeof h);c->h=(JgcHeader *)c->base;c->vert_stride=28;
    if(far_count){unsigned extension[3]={0,51,80};memcpy(extension,"JCL1",4);memcpy(c->base+68,extension,sizeof extension);}
    c->chars=(JgcChar *)chars_data(c,h.off_chars);c->bones=(JgcBone *)chars_data(c,h.off_bones);
    c->batch=(JgcBatch *)chars_data(c,h.off_batches);c->verts=chars_data(c,h.off_verts);
    c->idx=(unsigned short *)chars_data(c,h.off_idx);c->tex=(JgcTex *)chars_data(c,h.off_tex);
    c->motions=(JgcMotion *)chars_data(c,h.off_motions);
    c->lighting_source=JGR_ROSTER_ALLOC(64,roster_align(h.n_batches*4));if(!c->lighting_source)goto failed;
    c->source_vertices=top[3];c->source_geometry_hash=top[5];c->source_models=top[4];
    unsigned bone=0,batch=0,vert=0,index=0,tex=0,motion=0,far_model=51;
    unsigned channels=h.off_motions+h.n_motions*8,keys=h.off_keys,pixels=h.off_pix;
    result=-4;
    if(shared && roster_load_pools(fd,c,pools,channels))goto failed;
    for(unsigned ci=0;ci<51;ci++)if(mask&(1ULL<<ci)) {
        const JgcHeader *m=models+ci;const CharRosterEntry *e=entries+ci;JgcChar *ch=c->chars+ci;
        unsigned source_channels=m->off_motions+m->n_motions*8;
        unsigned cb=m->off_keys-source_channels,kb=m->off_pix-m->off_keys;
        if(roster_read(fd,e->offset+m->off_chars,ch,sizeof *ch) || ch->bone0 || ch->motion0 ||
           !ch->nbones || ch->nbones>64 || ch->nbones*m->n_chars!=m->n_bones || ch->nmotions!=m->n_motions ||
           roster_read(fd,e->offset+m->off_bones,c->bones+bone,m->n_bones*sizeof(JgcBone)) ||
           roster_read(fd,e->offset+m->off_batches,c->batch+batch,m->n_batches*sizeof(JgcBatch)) ||
           roster_read(fd,e->offset+m->off_verts,(unsigned char *)c->verts+vert*28,m->n_verts*28) ||
           roster_read(fd,e->offset+m->off_idx,c->idx+index,m->n_idx*2) ||
           roster_read(fd,e->offset+m->off_tex,c->tex+tex,m->n_tex*sizeof(JgcTex)) ||
           roster_read(fd,e->offset+m->off_motions,c->motions+motion,m->n_motions*8) ||
           (!shared && (roster_read(fd,e->offset+source_channels,chars_data(c,channels),cb) ||
                        roster_read(fd,e->offset+m->off_keys,chars_data(c,keys),kb))) ||
           roster_read(fd,e->offset+m->off_pix,chars_data(c,pixels),e->bytes-m->off_pix) ||
           roster_read(fd,e->map,c->lighting_source+batch,m->n_batches*4))goto failed;
        if(m->n_chars==2) {
            unsigned extension[4];JgcChar *low=c->chars+far_model;
            if(m->off_chars<84 || roster_read(fd,e->offset+68,extension,sizeof extension) ||
               memcmp(extension,"JCL1",4) || extension[1]!=1 || extension[2]!=80 || extension[3]!=1 ||
               roster_read(fd,e->offset+m->off_chars+sizeof *ch,low,sizeof *low) ||
               low->bone0!=ch->nbones || low->nbones!=ch->nbones || low->motion0 || low->nmotions!=ch->nmotions)goto failed;
            low->bone0+=bone;low->motion0=motion;((unsigned *)(c->base+80))[ci]=far_model++;
        }
        ch->bone0=bone;ch->motion0=motion;
        for(unsigned j=0;j<m->n_bones;j++) {
            JgcBone *b=c->bones+bone+j;
            if(b->parent>=(int)j || b->parent<-1 || b->batch0>m->n_batches || b->nbatch>m->n_batches-b->batch0)goto failed;
            if(b->parent>=0)b->parent+=bone;
            b->batch0+=batch;
        }
        for(unsigned j=0;j<m->n_batches;j++) {
            JgcBatch *b=c->batch+batch+j;
            if(b->vert_off>m->n_verts || b->n_vert>m->n_verts-b->vert_off || b->idx_off>m->n_idx ||
               b->n_idx>m->n_idx-b->idx_off || b->tex>=m->n_tex ||
               c->lighting_source[batch+j]>top[3] || b->n_vert>top[3]-c->lighting_source[batch+j])goto failed;
            for(unsigned k=0;k<b->n_idx;k++)if(c->idx[index+b->idx_off+k]>=b->n_vert)goto failed;
            b->vert_off+=vert;b->idx_off+=index;b->tex+=tex;
        }
        for(unsigned j=0;j<m->n_tex;j++) {
            JgcTex *t=c->tex+tex+j;
            unsigned palette=1024,image=(unsigned)t->w*t->h;
            if(!t->w || !t->h || t->w>512 || t->h>512 || t->off_clut<m->off_pix || t->off_pix<m->off_pix)goto failed;
            if(t->mip_layout) {
                /* A picture with its authored chain: the palette lies between
                   the two offsets, one image per level follows it. The
                   section's texture area lands on a 64-byte boundary, so
                   the offset inside it decides the GE's 16-byte alignment. */
                image=model_mip_chain_bytes(t->w,t->h,t->mip_layout);palette=t->off_pix-t->off_clut;
                if(!image || !model_mip_palette_valid(t->mip_layout,t->off_clut,t->off_pix) || ((t->off_pix-m->off_pix)&15))goto failed;
            }
            if(!roster_range(t->off_clut,palette,e->bytes) || !roster_range(t->off_pix,image,e->bytes))goto failed;
            t->off_clut+=pixels-m->off_pix;t->off_pix+=pixels-m->off_pix;
        }
        for(unsigned j=0;j<m->n_motions;j++) {
            JgcMotion *mo=c->motions+motion+j;
            if(shared) {
                unsigned local;
                if(mo->chan0%sizeof(JgcChan) ||
                   !roster_pool_offset(pools,mo->chan0,ch->nbones,sizeof(JgcChan),&local))goto failed;
                mo->chan0=channels+local;
                continue;
            }
            if(mo->chan0<source_channels || mo->chan0>m->off_keys || ch->nbones*24>m->off_keys-mo->chan0 ||
               (mo->chan0-source_channels)%24)goto failed;
            mo->chan0+=channels-source_channels;
        }
        /* Channel tables can be shared by several motions. Relocate each
           stored row once, not once per reference to that table. */
        for(unsigned at=0;!shared && at+24<=cb;at+=24) {
            unsigned *cn=(unsigned *)chars_data(c,channels+at);
            for(unsigned kind=0;kind<3;kind++) {
                unsigned stride=kind==1 ? 6:12,n=cn[kind*2],off=cn[kind*2+1];
                if(off>kb || n>(kb-off)/stride || off%(kind==1 ? 2:4))goto failed;
                cn[kind*2+1]+=keys-h.off_keys;
            }
        }
        bone+=m->n_bones;batch+=m->n_batches;vert+=m->n_verts;index+=m->n_idx;tex+=m->n_tex;motion+=m->n_motions;
        if(!shared){channels+=cb;keys+=kb;}
        pixels+=roster_align(e->bytes-m->off_pix);asset_progress();
    }
    if(!chars_validate_source_lod(c))goto failed;
    free(pools[0].spans);free(pools[1].spans);
    sceIoClose(fd);c->resident_mask=mask;c->resident_bytes=size+h.n_batches*4;
    restore_actor_glow(c);prepare_char_samplers(c);prepare_render_bounds(c);prepare_motion_bounds(c,size);prepare_batch_owners(c);sceKernelDcacheWritebackAll();return 0;
failed:
    free(pools[0].spans);free(pools[1].spans);sceIoClose(fd);chars_free(c);return result;
}
