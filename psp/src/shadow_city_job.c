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
        float depth=0.f;
        if(s->city_lods) {
            float center[3];
            if(!prepared)transform(center,p->matrix,m->center);
            depth=shadow_city_center_depth(view,prepared ? prepared->center:center);
        }
        if(slot) {
            float (*linear)[3]=job->rotations->vertices[slot-1];
            unsigned bit=1u<<(slot-1);
            if(!(job->rotations->valid&bit)) {
                float matrix[16];chars_affine_multiply_distinct(matrix,view,p->matrix);
                for(unsigned j=0;j<m->nv;j++)for(unsigned k=0;k<3;k++) {
                    const float *row=matrix+k*4;
                    linear[j][k]=row[0]*v[j][0]+row[1]*v[j][1]+row[2]*v[j][2];
                }
                job->rotations->min_z[slot-1]=job->rotations->max_z[slot-1]=0.f;
                if(shadow_city_has_tiers(s->city_lods,p->model)) {
                    /* Camera-space depths before translation are shared across instances. */
                    float min_z=linear[0][2],max_z=min_z;
                    for(unsigned j=1;j<m->nv;j++) {
                        float z=linear[j][2];
                        if(z<min_z)min_z=z;
                        if(z>max_z)max_z=z;
                    }
                    job->rotations->min_z[slot-1]=min_z;
                    job->rotations->max_z[slot-1]=max_z;
                }
                job->rotations->valid|=bit;
            }
            float translation[3];
            for(unsigned k=0;k<3;k++) {
                const float *row=view+k*4;
                translation[k]=(((0.f+row[0]*position[0])+row[1]*position[1])+row[2]*position[2])+row[3];
            }
            const ShadowCityMesh *mesh=shadow_city_view_mesh(s->city_lods,p->model,depth,m->radius,job->far_depth,
                -(job->rotations->max_z[slot-1]+translation[2]),-(job->rotations->min_z[slot-1]+translation[2]));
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
            float nearest=depth-m->radius,farthest=depth+m->radius;
            /* A caller without a rotation cache still chooses the same mesh. */
            if(prepared && prepared->rotation_slot && job->far_depth>0.f && shadow_city_has_tiers(s->city_lods,p->model)) {
                float bounds[2];
                shadow_city_linear_depth(matrix+8,v,m->nv,bounds);
                nearest=-(bounds[1]+matrix[11]);farthest=-(bounds[0]+matrix[11]);
            }
            job->mesh=shadow_city_view_mesh(s->city_lods,p->model,depth,m->radius,job->far_depth,nearest,farthest);
            const ShadowCityMesh *mesh=job->mesh;
            const uint8_t *map=mesh ? (const void *)(mesh->indices+mesh->ni):NULL;
            unsigned nv=mesh ? mesh->nv:m->nv;
            for(unsigned j=0;j<nv;j++)transform(job->vertices[j],matrix,v[map ? map[j]:j]);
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
