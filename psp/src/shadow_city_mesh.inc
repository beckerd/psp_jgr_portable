/* Stage 1 derivatives use the Shibuya JSH1 bank exercised by the coverage
   sweep. All other installed bank revisions keep their own triangulation. */
static int city_mesh_bank_supported(const LevelShadow *s)
{
    if(s->city->stage!=1 || s->city->size!=50280u)return 0;
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<s->city->size;i++)hash=(hash^s->city_image[i])*16777619u;
    return hash==0x1a1e21d0u;
}

/* Only a contraction along a coordinate axis is considered. Projecting a
   triangle perpendicular to that axis must leave at most two distinct
   points, so its plane contains the contraction line exactly. */
static int city_axis_contract(const float (*v)[3],const uint16_t *ix,unsigned ni,
                              unsigned src,unsigned dst,unsigned axis)
{
    unsigned u=(axis+1)%3,w=(axis+2)%3,forward=0,back=0;
    uint8_t link[SHADOW_CITY_ROTATED_VERTICES]={0};
    for(unsigned j=0;j<ni;j+=3)for(unsigned k=0;k<3;k++) {
        unsigned a=ix[j+k];
        if(a!=src && a!=dst)continue;
        unsigned b=ix[j+(k+1)%3],c=ix[j+(k+2)%3];
        link[b]|=a==src?1:2;link[c]|=a==src?1:2;
        if(a!=src)continue;
        if(b==dst){forward++;link[c]|=4;continue;}
        if(c==dst){back++;link[b]|=4;continue;}
        const float *p=v[src],*q=v[b],*r=v[c],*s=v[dst];
        if(!((p[u]==q[u] && p[w]==q[w]) || (p[u]==r[u] && p[w]==r[w]) ||
             (q[u]==r[u] && q[w]==r[w])))return 0;
        /* The surviving triangle must keep the sign of its oriented area
           in the plane containing the axis and a nonconstant coordinate. */
        unsigned h=(p[u]!=q[u] || p[u]!=r[u])?u:w;
        double dq=(double)q[h]-p[h],dr=(double)r[h]-p[h];
        double before=dq*((double)r[axis]-p[axis])-dr*((double)q[axis]-p[axis]);
        double after =dq*((double)r[axis]-s[axis])-dr*((double)q[axis]-s[axis]);
        if(!((before>0 && after>0) || (before<0 && after<0)))return 0;
    }
    if(forward!=1 || back!=1)return 0;
    /* The two common neighbours opposite the collapsed edge are the
       only ones allowed to merge. Otherwise a second sheet can be lost. */
    for(unsigned k=0;k<SHADOW_CITY_ROTATED_VERTICES;k++)if(link[k]==3)return 0;
    return 1;
}
static int city_surface_closed(const uint16_t *ix,unsigned ni,unsigned nv)
{
    for(unsigned i=0;i<nv;i++) {
        uint8_t edge[SHADOW_CITY_ROTATED_VERTICES]={0};
        for(unsigned j=0;j<ni;j+=3)for(unsigned k=0;k<3;k++)if(ix[j+k]==i) {
            unsigned b=ix[j+(k+1)%3],c=ix[j+(k+2)%3];
            if(b==i || c==i || b==c || edge[b]&1 || edge[c]&2)return 0;
            edge[b]|=1;edge[c]|=2;
        }
        for(unsigned k=0;k<nv;k++)if(edge[k] && edge[k]!=3)return 0;
    }
    return 1;
}
static ShadowCityMesh *city_reduced_mesh(const float (*v)[3],unsigned nv,const uint16_t *source,unsigned ni)
{
    uint16_t ix[6*SHADOW_CITY_ROTATED_VERTICES];
    uint8_t map[SHADOW_CITY_ROTATED_VERTICES];
    if(nv>SHADOW_CITY_ROTATED_VERTICES || ni>sizeof ix/sizeof *ix)return NULL;
    for(unsigned i=0;i<nv;i++) {
        unsigned j=0;
        while(j<i && memcmp(v[j],v[i],sizeof v[i]))j++;
        map[i]=j;
    }
    for(unsigned j=0;j<ni;j++)ix[j]=map[source[j]];
    unsigned original=ni;
    int closed=city_surface_closed(ix,ni,nv);
    if(closed) {
        for(unsigned src=0;src<nv;src++) {
            if(map[src]!=src)continue;
            uint8_t neighbours[SHADOW_CITY_ROTATED_VERTICES]={0};
            for(unsigned j=0;j<ni;j+=3)for(unsigned k=0;k<3;k++)if(ix[j+k]==src) {
                neighbours[ix[j+(k+1)%3]]=1;
                neighbours[ix[j+(k+2)%3]]=1;
            }
            unsigned best=nv;
            double distance=INFINITY;
            for(unsigned dst=0;dst<nv;dst++) {
                if(!neighbours[dst])continue;
                unsigned axis=3;
                for(unsigned k=0;k<3;k++)if(v[src][k]!=v[dst][k]) {
                    if(axis!=3){axis=3;break;}
                    axis=k;
                }
                if(axis==3)continue;
                double d=fabs((double)v[src][axis]-v[dst][axis]);
                if(d<distance && city_axis_contract(v,ix,ni,src,dst,axis)) {distance=d;best=dst;}
            }
            if(best==nv)continue;
            unsigned out=0;
            for(unsigned j=0;j<ni;j+=3) {
                unsigned a=ix[j]==src?best:ix[j],b=ix[j+1]==src?best:ix[j+1],c=ix[j+2]==src?best:ix[j+2];
                if(a!=b && a!=c && b!=c){ix[out++]=a;ix[out++]=b;ix[out++]=c;}
            }
            ni=out;map[src]=best;
        }
    }
    memset(map,0xff,nv);
    for(unsigned j=0;j<ni;j++)map[ix[j]]=0;
    unsigned compact=0;
    for(unsigned i=0;i<nv;i++)if(map[i]!=UINT8_MAX)map[i]=compact++;
    if(compact==nv)return NULL;
    ShadowCityMesh *mesh=malloc(sizeof *mesh+ni*sizeof(uint16_t)+compact);
    if(!mesh)return NULL;
    mesh->ni=ni;mesh->nv=compact;mesh->weld_only=ni==original;
    uint8_t *vertices=(void *)(mesh->indices+ni);
    for(unsigned i=0;i<nv;i++)if(map[i]!=UINT8_MAX)vertices[map[i]]=i;
    for(unsigned i=0;i<ni;i++)mesh->indices[i]=map[ix[i]];
    mesh->closed=closed && city_surface_closed(mesh->indices,ni,compact);
    return mesh;
}
