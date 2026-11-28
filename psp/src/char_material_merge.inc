/* Compile adjacent compatible strips in their existing pass order.
   Vertices still carry their original owner IDs, so all fragments retain
   their exact animation. The default helper keeps transparent strips
   separate for per-strip depth sorting; ordered owners may also join them.
   Uses the bank's existing
   storage; temporary compilation buffers are released before returning. */
static unsigned merge_material_batches(Chars *c,int merge_transparent,int ordered_pair,const unsigned char *keep_nodes)
{
    if(!c || !c->h || c->geometry || c->lighting || c->lighting_source || c->indexed_prepare ||
       c->vert_stride<28 || !c->h->n_batches || !c->h->n_idx)return 0;
    const JgcHeader *h=c->h;unsigned old_batches=h->n_batches;
    if(old_batches>8192 || h->n_chars>4096 || h->n_bones>65536 || h->n_idx>1048576)return 0;
    /* Only exclusively owned, contiguous model/bone/batch directories may
       be rewritten. Shared/paged banks keep their ordinary traversal. */
    unsigned bone_end=0,batch_end=0;
    for(unsigned ci=0;ci<h->n_chars;ci++) {
        const JgcChar *ch=c->chars+ci;
        if(!ch->nbones || ch->bone0!=bone_end || ch->nbones>h->n_bones-bone_end)return 0;
        for(unsigned bi=0;bi<ch->nbones;bi++) {
            const JgcBone *bone=c->bones+ch->bone0+bi;
            if(bone->nbatch && (bone->batch0!=batch_end || bone->nbatch>old_batches-batch_end))return 0;
            batch_end+=bone->nbatch;
        }
        bone_end+=ch->nbones;
    }
    if(bone_end!=h->n_bones || batch_end!=old_batches)return 0;
    /* The ordered path also packs each strip's vertices beside its peers.
       Otherwise a joined span skins intervening vertices from the other
       pass again. Shared/overlapping source ranges may exceed the bank's
       existing storage: leave those banks alone rather than grow them. */
    unsigned vertex_count=0;
    if(merge_transparent) {
        if(h->n_verts>1048576u || c->vert_stride>256)return 0;
        for(unsigned i=0;i<old_batches;i++) {
            if(c->batch[i].n_vert>h->n_verts-vertex_count)return 0;
            vertex_count+=c->batch[i].n_vert;
        }
    }
    JgcBatch *batches=malloc(old_batches*sizeof *batches);
    JgcBone *bones=malloc(h->n_bones*sizeof *bones);
    unsigned short *indices=malloc(h->n_idx*sizeof *indices);
    unsigned char *vertices=merge_transparent ? malloc((size_t)vertex_count*c->vert_stride):NULL;
    unsigned count=0,used=0,vertex_used=0,merged=0;
    if(!batches || !bones || !indices || (merge_transparent && !vertices))goto done;
    memcpy(bones,c->bones,h->n_bones*sizeof *bones);
    for(unsigned ci=0;ci<h->n_chars;ci++) {
        const JgcChar *ch=c->chars+ci;unsigned first=count;
        int by_node=keep_nodes && keep_nodes[ci];
        for(unsigned pass=0;pass<(by_node ? 1u:2u);pass++) {
            JgcBatch *previous=NULL;
            for(unsigned bi=0;bi<ch->nbones;bi++) {
                const JgcBone *bone=c->bones+ch->bone0+bi;
                if(by_node){previous=NULL;bones[ch->bone0+bi].batch0=count;}
                for(unsigned j=bone->batch0;j<bone->batch0+bone->nbatch;j++) {
                    const JgcBatch *b=c->batch+j;
                    if(!by_node && (b->flags&1u)!=pass)continue;
                    if(b->vert_off>h->n_verts || b->n_vert>h->n_verts-b->vert_off ||
                       b->idx_off>h->n_idx || b->n_idx>h->n_idx-b->idx_off || b->n_idx>h->n_idx-used)goto done;
                    /* Bound each joined span to the CPU vertex workspace.
                       The ordered path packs away gaps between strips. */
                    unsigned start=merge_transparent ? vertex_used:b->vert_off;
                    int join=(!pass || (merge_transparent && (ordered_pair<0 || ci/2==(unsigned)ordered_pair))) && previous && b->n_vert && b->n_idx && previous->n_idx &&
                        !(b->n_idx%3) && !(previous->n_idx%3) && previous->flags==b->flags && previous->tex==b->tex &&
                        start>=previous->vert_off && start-previous->vert_off<=CHAR_CPU_SKIN_VERTICES &&
                        b->n_vert<=CHAR_CPU_SKIN_VERTICES-(start-previous->vert_off) &&
                        (unsigned)previous->n_idx+b->n_idx<=65535u;
                    if(!join){previous=batches+count++;*previous=*b;previous->idx_off=used;previous->vert_off=start;}
                    unsigned offset=start-previous->vert_off;
                    const unsigned short *source=chars_batch_indices(c,b);
                    for(unsigned k=0;k<b->n_idx;k++) {
                        if(source[k]>=b->n_vert)goto done;
                        indices[used++]=(unsigned short)(source[k]+offset);
                    }
                    if(join) {
                        unsigned end=offset+b->n_vert;
                        if(end>previous->n_vert)previous->n_vert=(unsigned short)end;
                        previous->n_idx+=b->n_idx;
                    }
                    if(vertices) {
                        memcpy(vertices+(size_t)vertex_used*c->vert_stride,chars_batch_vertices(c,b),(size_t)b->n_vert*c->vert_stride);
                        vertex_used+=b->n_vert;
                    }
                }
                if(by_node)bones[ch->bone0+bi].nbatch=count-bones[ch->bone0+bi].batch0;
            }
        }
        if(!by_node)for(unsigned bi=0;bi<ch->nbones;bi++) {
            bones[ch->bone0+bi].batch0=first;
            bones[ch->bone0+bi].nbatch=bi ? 0:count-first;
        }
    }
    if(count==old_batches)goto done;
    forget_packets(c);
    memcpy(c->bones,bones,h->n_bones*sizeof *bones);
    memcpy(c->batch,batches,count*sizeof *batches);memcpy(c->idx,indices,used*sizeof *indices);
    if(vertices)memcpy(c->verts,vertices,(size_t)vertex_used*c->vert_stride);
#ifdef __PSP__
    /* Resident CPU-lit draws submit these indices directly to the GE.
       chars_load published the original indices before this rewrite. */
    sceKernelDcacheWritebackRange(c->idx,used*sizeof *c->idx);
    sceKernelDcacheWritebackRange(c->bones,h->n_bones*sizeof *c->bones);
    sceKernelDcacheWritebackRange(c->batch,count*sizeof *c->batch);
    if(vertices)sceKernelDcacheWritebackRange(c->verts,vertex_used*c->vert_stride);
#endif
    c->h->n_batches=count;merged=old_batches-count;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(c->h,sizeof *c->h);
#endif
    owner_storage_bytes-=c->batch_owner_bytes;free(c->batch_owner_offsets);
    c->batch_owner_offsets=NULL;c->batch_owner_bytes=0;prepare_batch_owners(c);
done:
    free(vertices);free(indices);free(bones);free(batches);return merged;
}
unsigned chars_merge_material_batches(Chars *c)
{return merge_material_batches(c,0,-1,NULL);}
/* Only for owners that never depth-sort individual material strips.
   Adjacent equal-state translucent triangles retain their exact order; a
   merge changes submission boundaries, never the PVR list or blend state. */
unsigned chars_merge_material_ordered(Chars *c)
{return merge_material_batches(c,1,-1,NULL);}
unsigned chars_merge_material_ordered_nodes(Chars *c,const unsigned char *keep_nodes)
{return merge_material_batches(c,1,-1,keep_nodes);}
/* Other models in the same bank may depth-sort their individual alpha strips. */
unsigned chars_merge_material_pair(Chars *c,unsigned pair)
{return merge_material_batches(c,1,(int)pair,NULL);}
