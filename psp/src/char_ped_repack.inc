/* Legacy JPN1 files can join disconnected strips with repeated indices.
   Compile validated source groups into the pinned GE plan once. Both the
   CPU and ME draw that same immutable data. */
static unsigned ped_native_plan_count(const PedNativeGroup *g)
{
    if(g->strip && g->nindices!=g->triangles+2u)return 3u*g->triangles;
    return g->nindices;
}

static void ped_native_write_index(unsigned char *out,unsigned width,unsigned i,unsigned short index)
{
    if(width==1)out[i]=(unsigned char)index;
    else ((unsigned short *)out)[i]=index;
}
static void ped_native_plan_group(PedNativeGroup *group,unsigned char *out,unsigned width,
                                  const PedNativeGroup *source,const unsigned short *indices,
                                  unsigned first)
{
    *group=*source;
    group->first_index=first;
    group->nindices=ped_native_plan_count(source);
    const unsigned short *idx=indices+source->first_index;
    if(!source->strip || source->nindices==source->triangles+2u) {
        if(width==2)memcpy(out,idx,source->nindices*sizeof *idx);
        else for(unsigned i=0;i<source->nindices;i++)out[i]=(unsigned char)idx[i];
        return;
    }
    group->strip=0;unsigned used=0;
    for(unsigned j=2;j<source->nindices;j++) {
        unsigned short a=idx[j-2],b=idx[j-1],c=idx[j];
        if(a==b || a==c || b==c)continue;
        ped_native_write_index(out,width,used++,j&1 ? b:a);
        ped_native_write_index(out,width,used++,j&1 ? a:b);
        ped_native_write_index(out,width,used++,c);
    }
}
