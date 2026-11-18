#include "shadow_city_job.h"

static void transform(float out[3],const float matrix[12],const float v[3])
{
    for(unsigned k=0;k<3;k++)
        out[k]=matrix[k*4]*v[0]+matrix[k*4+1]*v[1]+matrix[k*4+2]*v[2]+matrix[k*4+3];
}
static int in_frustum(const ShadowCityModel *model,const ShadowCityPlacement *placement,
                      const float planes[6][4],const float lengths[6])
{
    if(!planes)return 1;
    float c[3];transform(c,placement->matrix,model->center);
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
        const float position[3]={p->matrix[3],p->matrix[7],p->matrix[11]};
        if((vis && !shadow_city_visible(vis,&job->range,p->sector,position)) ||
           !in_frustum(m,p,planes,job->plane_length))
            return ++job->placement==s->city->placements;
        float matrix[16];chars_affine_multiply_distinct(matrix,view,p->matrix);
        const float (*v)[3]=(const void *)(s->city_image+m->vertices);
        for(unsigned j=0;j<m->nv;j++)transform(job->vertices[j],matrix,v[j]);
    }
    const uint16_t *indices=(const void *)(s->city_image+m->indices);
    unsigned n=m->ni-job->index;
    if(n>192)n=192;
    submit(context,job->vertices,m->nv,indices+job->index,n);
    job->index+=n;
    if(job->index==m->ni){job->index=0;job->placement++;}
    return job->placement==s->city->placements;
}
