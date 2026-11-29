/* Compare directed edge incidence and the multiset of wound faces in the
   original nonmanifold neighborhoods against the derived model. */
static void city_check_open_variant(const float (*v)[3],unsigned nv,
                                    const uint16_t *source,unsigned ni,const ShadowCityMesh *mesh)
{
    uint16_t original[CITY_MESH_INDICES],reduced[CITY_MESH_INDICES];
    uint8_t alias[SHADOW_CITY_ROTATED_VERTICES],irregular[SHADOW_CITY_ROTATED_VERTICES]={0};
    uint8_t edges[2][SHADOW_CITY_ROTATED_VERTICES][SHADOW_CITY_ROTATED_VERTICES]={0};
    const uint8_t *positions=(const void *)(mesh->indices+mesh->ni);
    for(unsigned i=0;i<nv;i++) {
        unsigned j=0;
        while(j<i && memcmp(v[i],v[j],sizeof v[i]))j++;
        alias[i]=j;
    }
    for(unsigned j=0;j<ni;j++)original[j]=alias[source[j]];
    for(unsigned j=0;j<mesh->ni;j++)reduced[j]=alias[positions[mesh->indices[j]]];
    const uint16_t *tris[2]={original,reduced};
    const unsigned counts[2]={ni,mesh->ni};
    for(unsigned m=0;m<2;m++)for(unsigned j=0;j<counts[m];j+=3)for(unsigned k=0;k<3;k++) {
        const uint16_t *f=tris[m]+j;
        edges[m][f[k]][f[(k+1)%3]]++;
    }
    unsigned bad_edges=0;
    for(unsigned a=0;a<nv;a++)for(unsigned b=0;b<a;b++) {
        unsigned before=edges[0][a][b],back=edges[0][b][a],after=edges[1][a][b],reverse=edges[1][b][a];
        if((before || back) && (before!=1 || back!=1)) {
            assert(before==after && back==reverse);
            irregular[a]=irregular[b]=1;bad_edges++;
        } else assert((!after && !reverse) || (after==1 && reverse==1));
    }
    assert(bad_edges==3);
    uint8_t used[CITY_MESH_INDICES/3]={0};
    unsigned preserved=0;
    for(unsigned i=0;i<ni;i+=3) {
        const uint16_t *f=original+i;
        if(!irregular[f[0]] && !irregular[f[1]] && !irregular[f[2]])continue;
        unsigned j=0;
        for(;j<mesh->ni;j+=3) {
            if(used[j/3])continue;
            const uint16_t *g=reduced+j;
            unsigned k=0;
            while(k<3 && !(g[k]==f[0] && g[(k+1)%3]==f[1] && g[(k+2)%3]==f[2]))k++;
            if(k<3)break;
        }
        assert(j<mesh->ni);
        used[j/3]=1;preserved++;
    }
    assert(preserved==14);
    for(unsigned i=0;i<mesh->ni;i+=3) {
        const uint16_t *f=reduced+i;
        assert(used[i/3] || (!irregular[f[0]] && !irregular[f[1]] && !irregular[f[2]]));
    }
    for(unsigned m=0;m<2;m++) {
        uint8_t seen[SHADOW_CITY_ROTATED_VERTICES]={0};
        unsigned components=0;
        for(unsigned i=0;i<counts[m];i++) {
            unsigned start=tris[m][i];
            if(seen[start])continue;
            unsigned stack[SHADOW_CITY_ROTATED_VERTICES],size=1;
            stack[0]=start;seen[start]=1;components++;
            while(size) {
                unsigned cur=stack[--size];
                for(unsigned j=0;j<nv;j++)if(!seen[j] && (edges[m][cur][j] || edges[m][j][cur])) {
                    seen[j]=1;stack[size++]=j;
                }
            }
        }
        assert(components==7);
    }
}
