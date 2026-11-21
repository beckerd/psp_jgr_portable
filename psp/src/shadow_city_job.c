#include "shadow_city_job.h"

static void transform(float out[3],const float matrix[12],const float v[3])
{
    for(unsigned k=0;k<3;k++)
        out[k]=matrix[k*4]*v[0]+matrix[k*4+1]*v[1]+matrix[k*4+2]*v[2]+matrix[k*4+3];
}
static int in_frustum(const ShadowCityModel *model,const ShadowCityPlacement *placement,const ShadowCityPrepared *prepared,
                      const float planes[6][4],const float lengths[6])
{
    if(!planes)return 1;
    float center[3];const float *c;
    if(prepared)c=prepared->center;
    else {transform(center,placement->matrix,model->center);c=center;}
    for(unsigned i=0;i<6;i++) {
        const float *p=planes[i];float d=p[0]*c[0]+p[1]*c[1]+p[2]*c[2]+p[3];
        if(d < -model->radius*lengths[i]-.05f)return 0;
    }
    return 1;
}
int shadow_city_job_step(ShadowCityJob *job,const LevelShadow *s,const ShadowCityVisibility *vis,
                         const float view[16],const float planes[6][4],LevelShadowSubmit submit,void *context)
{
    if(!s || !s->city || job->placement>=s->city->placements || !submit || (vis && !vis->sectors))return 1;
    if(!job->placement && !job->index) {
        if(vis)job->range=shadow_city_range(vis);
        if(planes)for(unsigned i=0;i<6;i++) {
            const float *p=planes[i];job->plane_length[i]=sqrtf(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
        }
    }
    const ShadowCityPlacement *p=s->placements+job->placement;
    const ShadowCityModel *m=s->models+p->model;
    if(!job->index) {
        job->mesh=NULL;
        const float position[3]={p->matrix[3],p->matrix[7],p->matrix[11]};
        const ShadowCityPrepared *prepared=s->city_prepared ? s->city_prepared+job->placement:NULL;
        if((vis && !shadow_city_visible(vis,&job->range,p->sector,position)) ||
           !in_frustum(m,p,prepared,planes,job->plane_length)) {
            /* Consume a short run of excluded sectors in this chunk. The
               frame dispatcher handles the two shared owners individually.
               Leave the next candidate for its own transform and callback. */
            unsigned limit=job->placement+8;
            do {
                if(++job->placement==s->city->placements)return 1;
                unsigned sector=s->placements[job->placement].sector;
                if(!vis || !vis->restricted || job->placement==s->shared_city_first ||
                   job->placement==s->shared_city_second || (vis->mask[sector/32]&(1u<<(sector%32))))break;
            } while(job->placement<limit);
            return 0;
        }
        const float (*v)[3]=(const void *)(s->city_image+m->vertices);
        unsigned slot=prepared && job->rotations ? prepared->rotation_slot:0;
        if(slot) {
            float (*linear)[3]=job->rotations->vertices[slot-1];
            unsigned bit=1u<<(slot-1);
            if(!(job->rotations->valid&bit)) {
                float matrix[16];chars_affine_multiply_distinct(matrix,view,p->matrix);
                for(unsigned j=0;j<m->nv;j++)for(unsigned k=0;k<3;k++) {
                    const float *row=matrix+k*4;
                    linear[j][k]=row[0]*v[j][0]+row[1]*v[j][1]+row[2]*v[j][2];
                }
                job->rotations->valid|=bit;
            }
            float translation[3];
            for(unsigned k=0;k<3;k++) {
                const float *row=view+k*4;
                translation[k]=(((0.f+row[0]*position[0])+row[1]*position[1])+row[2]*position[2])+row[3];
            }
            const ShadowCityMesh *mesh=s->city_mesh[slot-1];
            if(mesh && !mesh->weld_only) {
                const float *c=prepared->center;
                float depth=-(view[8]*c[0]+view[9]*c[1]+view[10]*c[2]+view[11]);
                /* Keep original triangulation close to the eye and across
                   depth clipping planes. Depth-fail volumes can emit far caps. */
                if(!(depth>m->radius+128.f && depth+m->radius+64.f<job->far_depth))mesh=NULL;
            }
            job->mesh=mesh;
            if(mesh) {
                const uint8_t *source=(const void *)(mesh->indices+mesh->ni);
                for(unsigned j=0;j<mesh->nv;j++)for(unsigned k=0;k<3;k++)
                    job->vertices[j][k]=linear[source[j]][k]+translation[k];
            } else {
                for(unsigned j=0;j<m->nv;j++)for(unsigned k=0;k<3;k++)
                    job->vertices[j][k]=linear[j][k]+translation[k];
            }
        } else {
            float matrix[16];chars_affine_multiply_distinct(matrix,view,p->matrix);
            for(unsigned j=0;j<m->nv;j++)transform(job->vertices[j],matrix,v[j]);
        }
    }
    const ShadowCityMesh *mesh=job->mesh;
    const uint16_t *indices=mesh?mesh->indices:(const void *)(s->city_image+m->indices);
    unsigned ni=mesh?mesh->ni:m->ni,nv=mesh?mesh->nv:m->nv;
    unsigned n=ni-job->index;
    if(n>192)n=192;
    submit(context,job->vertices,nv,indices+job->index,n);
    job->index+=n;
    if(job->index==ni){job->index=0;job->placement++;}
    return job->placement==s->city->placements;
}
