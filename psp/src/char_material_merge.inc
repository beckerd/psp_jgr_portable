/* Kogane's breakable panels submit dozens of tiny strips with identical
   materials. Compile adjacent opaque strips in their existing pass order.
   Vertices still carry their original owner IDs, so all fragments retain
   their exact opening/breaking animation. Transparent strips stay separate
   for the renderer's per-strip depth sorting. Uses the bank's existing
   storage; temporary compilation buffers are released before returning. */
unsigned chars_merge_material_batches(Chars *c)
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
    JgcBatch *batches=malloc(old_batches*sizeof *batches);
    JgcBone *bones=malloc(h->n_bones*sizeof *bones);
    unsigned short *indices=malloc(h->n_idx*sizeof *indices);
    unsigned count=0,used=0,merged=0;
    if(!batches || !bones || !indices)goto done;
    memcpy(bones,c->bones,h->n_bones*sizeof *bones);
    for(unsigned ci=0;ci<h->n_chars;ci++) {
        const JgcChar *ch=c->chars+ci;unsigned first=count;
        for(unsigned pass=0;pass<2;pass++) {
            JgcBatch *previous=NULL;
            for(unsigned bi=0;bi<ch->nbones;bi++) {
                const JgcBone *bone=c->bones+ch->bone0+bi;
                for(unsigned j=bone->batch0;j<bone->batch0+bone->nbatch;j++) {
                    const JgcBatch *b=c->batch+j;
                    if((b->flags&1u)!=pass)continue;
                    if(b->vert_off>h->n_verts || b->n_vert>h->n_verts-b->vert_off ||
                       b->idx_off>h->n_idx || b->n_idx>h->n_idx-b->idx_off || b->n_idx>h->n_idx-used)goto done;
                    /* Spanning intervening alpha vertices is harmless: only
                       opaque indices are appended. Bound the extra skin work
                       to the existing CPU vertex workspace. */
                    int join=!pass && previous && b->n_vert && b->n_idx && previous->n_idx &&
                        !(b->n_idx%3) && !(previous->n_idx%3) && previous->flags==b->flags && previous->tex==b->tex &&
                        b->vert_off>=previous->vert_off && b->vert_off-previous->vert_off<=CHAR_CPU_SKIN_VERTICES &&
                        b->n_vert<=CHAR_CPU_SKIN_VERTICES-(b->vert_off-previous->vert_off) &&
                        (unsigned)previous->n_idx+b->n_idx<=65535u;
                    if(!join){previous=batches+count++;*previous=*b;previous->idx_off=used;}
                    unsigned offset=b->vert_off-previous->vert_off;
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
                }
            }
        }
        for(unsigned bi=0;bi<ch->nbones;bi++) {
            bones[ch->bone0+bi].batch0=first;
            bones[ch->bone0+bi].nbatch=bi ? 0:count-first;
        }
    }
    if(count==old_batches)goto done;
    forget_packets(c);
    memcpy(c->bones,bones,h->n_bones*sizeof *bones);
    memcpy(c->batch,batches,count*sizeof *batches);memcpy(c->idx,indices,used*sizeof *indices);
#ifdef __PSP__
    /* Resident CPU-lit draws submit these indices directly to the GE.
       chars_load published the original indices before this rewrite. */
    sceKernelDcacheWritebackRange(c->idx,used*sizeof *c->idx);
    sceKernelDcacheWritebackRange(c->bones,h->n_bones*sizeof *c->bones);
    sceKernelDcacheWritebackRange(c->batch,count*sizeof *c->batch);
#endif
    c->h->n_batches=count;merged=old_batches-count;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(c->h,sizeof *c->h);
#endif
    owner_storage_bytes-=c->batch_owner_bytes;free(c->batch_owner_offsets);
    c->batch_owner_offsets=NULL;c->batch_owner_bytes=0;prepare_batch_owners(c);
done:
    free(indices);free(bones);free(batches);return merged;
}
