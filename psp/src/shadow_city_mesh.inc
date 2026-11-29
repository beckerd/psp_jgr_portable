#include "shadow_city_fence.h"

static int shadow_city_mesh_valid(const ShadowCityLodHeader *bank,const ShadowCityModel *source,unsigned offset)
{
    unsigned start=sizeof *bank+bank->models*sizeof(ShadowCityLodModel);
    if((offset&3) || offset<start || offset>bank->size || bank->size-offset<sizeof(ShadowCityMesh))return 0;
    const ShadowCityMesh *m=(const void *)((const unsigned char *)bank+offset);
    if(!m->ni || m->ni%3 || m->ni>source->ni || !m->nv || m->nv>source->nv ||
       (m->flags&~SHADOW_CITY_MESH_CLOSED) ||
       sizeof *m+m->ni*sizeof *m->indices+m->nv>bank->size-offset)return 0;
    const uint8_t *map=(const void *)(m->indices+m->ni);
    for(unsigned i=0;i<m->nv;i++)if(map[i]>=source->nv)return 0;
    for(unsigned i=0;i<m->ni;i++)if(m->indices[i]>=m->nv)return 0;
    return 1;
}

static int shadow_city_load_lods(LevelShadow *s,const char *city)
{
    char path[JGR_PORTABLE_PATH_MAX];
    const char *slash=strrchr(city,'/');
    size_t prefix=slash?(size_t)(slash+1-city):0;
    if(prefix+sizeof "cityshadowlod1.bin">sizeof path)return -1;
    memcpy(path,city,prefix);
    snprintf(path+prefix,sizeof path-prefix,"cityshadowlod%u.bin",s->city->stage);
    unsigned size=0;
    ShadowCityLodHeader *bank=(void *)shadow_read(path,&size);
    s->city_lods=bank;
    if(!bank || size<sizeof *bank || memcmp(bank->magic,"CSL1",4) || bank->stage!=s->city->stage ||
       bank->models!=s->city->models || bank->size!=size ||
       sizeof *bank+bank->models*sizeof(ShadowCityLodModel)>size || bank->source_hash!=shadow_city_source_hash(s->city_image,s->city->size))return -1;
    const ShadowCityLodModel *models=(const void *)(bank+1);
    for(unsigned i=0;i<bank->models;i++) {
        const ShadowCityLodModel *m=models+i;
        if(!shadow_city_mesh_valid(bank,s->models+i,m->near_mesh) ||
           (m->middle_mesh!=m->near_mesh && !shadow_city_mesh_valid(bank,s->models+i,m->middle_mesh)) ||
           (m->distant_mesh!=m->near_mesh && m->distant_mesh!=m->middle_mesh &&
            !shadow_city_mesh_valid(bank,s->models+i,m->distant_mesh)))return -1;
    }
    return 0;
}

/* The No. 540 wall receiver sections use the authored cap. Apply its existing
   fence offset after those sections are built and before publishing to the ME. */
static void kogane_fence_shadows(LevelShadow *s)
{
    if(s->city->stage!=2 || s->city->size!=78432u || s->city->placements<=41)return;
    uint32_t hash=s->city_lods ? s->city_lods->source_hash:shadow_city_source_hash(s->city_image,s->city->size);
    if(hash!=0x43809260u)return;
    const ShadowCityPlacement *fence=&s->placements[40];
    if(fence[0].sector!=66 || fence[0].model!=41 || fence[0].source!=0x8cd8117cu ||
       fence[1].sector!=66 || fence[1].model!=42 || fence[1].source!=0x8cd811a4u)return;
    ShadowCityModel *models=(void *)(s->city_image+s->city->off_models);
    ShadowCityModel *m=models+41;
    if(m[0].nv!=213 || m[0].ni!=1266 || m[1].nv!=188 || m[1].ni!=1116)return;
    for(unsigned i=0;i<2;i++,m++)
        shadow_city_extend_fence((void *)(s->city_image+m->vertices),(const void *)(s->city_image+m->indices),
                                 m->nv,m->ni,m->center,&m->radius,i);
}
