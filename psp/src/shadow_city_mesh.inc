static int city_bank_matches(const LevelShadow *s,unsigned stage,unsigned size,uint32_t expected)
{
    if(s->city->stage!=stage || s->city->size!=size)return 0;
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<size;i++)hash=(hash^s->city_image[i])*16777619u;
    return hash==expected;
}
static int city_mesh_bank_supported(const LevelShadow *s)
{
    return city_bank_matches(s,1,50280u,0x1a1e21d0u);
}

/* No. 540's yard fence sits about one unit inside the back of its shadow
   volume. From across the yard its depth can tie with the fence as the GE
   transforms the wall and the camera-relative shadow mesh in different spaces.
   Extend the fence-facing cap at load, keeping its winding and shared corners. */
static void extend_kogane_fence_cap(LevelShadow *s,ShadowCityModel *m,int opposite)
{
    float (*v)[3]=(void *)(s->city_image+m->vertices);
    const uint16_t *indices=(const void *)(s->city_image+m->indices);
    struct {float left[2],right[2];} corner[213]={0};
    for(unsigned i=0;i<m->ni;i+=3) {
        const float *a=v[indices[i]],*b=v[indices[i+1]],*c=v[indices[i+2]];
        float ux=b[0]-a[0],uy=b[1]-a[1],uz=b[2]-a[2];
        float vx=c[0]-a[0],vy=c[1]-a[1],vz=c[2]-a[2];
        float nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx;
        float length=sqrtf(nx*nx+nz*nz);
        if(fabsf(ny)>=.005f*length)continue; /* Also skips zero-area faces. */
        /* The six panels behind the tower face negative Z. The four at the
           other end of the yard face positive X and Z in their own mesh. */
        if(opposite ? (nz<=.02f*length || nx<=.05f*length) : nz>=-.2f*length)continue;
        nx/=length;nz/=length;
        for(unsigned k=0;k<3;k++) {
            unsigned j=indices[i+k];
            if(!corner[j].left[1] || nx<corner[j].left[0]) {
                corner[j].left[0]=nx;corner[j].left[1]=nz;
            }
            if(!corner[j].right[1] || nx>corner[j].right[0]) {
                corner[j].right[0]=nx;corner[j].right[1]=nz;
            }
        }
    }
    float radius2=m->radius*m->radius;
    for(unsigned j=0;j<m->nv;j++) {
        if(!corner[j].left[1])continue;
        /* The opposite cap faces the positive quadrant. One translation
           clears all four panels and preserves its collinear triangles. */
        if(opposite) {
            v[j][0]+=2.f;v[j][2]+=2.f;
        } else {
            /* Move a corner two units perpendicular to both adjacent panels. */
            float nx=corner[j].left[0]+corner[j].right[0];
            float nz=corner[j].left[1]+corner[j].right[1];
            float scale=4.f/(nx*nx+nz*nz);
            v[j][0]+=nx*scale;v[j][2]+=nz*scale;
        }
        float dx=v[j][0]-m->center[0],dy=v[j][1]-m->center[1],dz=v[j][2]-m->center[2];
        radius2=fmaxf(radius2,dx*dx+dy*dy+dz*dz);
    }
    if(radius2>m->radius*m->radius)m->radius=nextafterf(sqrtf(radius2),INFINITY);
}

static void kogane_fence_shadows(LevelShadow *s)
{
    if(!city_bank_matches(s,2,78432u,0x43809260u) || s->city->placements<=41)return;
    const ShadowCityPlacement *fence=&s->placements[40];
    if(fence[0].sector!=66 || fence[0].model!=41 || fence[0].source!=0x8cd8117cu ||
       fence[1].sector!=66 || fence[1].model!=42 || fence[1].source!=0x8cd811a4u)return;
    ShadowCityModel *models=(void *)(s->city_image+s->city->off_models);
    ShadowCityModel *m=models+41;
    if(m[0].nv!=213 || m[0].ni!=1266 || m[1].nv!=188 || m[1].ni!=1116)return;
    extend_kogane_fence_cap(s,m,0);
    extend_kogane_fence_cap(s,m+1,1);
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
