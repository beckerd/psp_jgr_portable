/* Frozen pre-hoist broadphase from checkpoint e6739b4.
   Preserve the infinite-edge contact rule and original per-edge arithmetic. */
static int body_edge_box_reference(const float *a,const float *b,const float *low,const float *high)
{
    float d[3],v[3],extent[3];
    for(int k=0;k<3;k++) {
        d[k]=b[k]-a[k];
        if(d[k]==0.f && (a[k]<low[k] || a[k]>high[k]))return 0;
        v[k]=(low[k]+high[k])*.5f-a[k];extent[k]=(high[k]-low[k])*.5f;
    }
    for(int k=0;k<3;k++) {
        int j=(k+1)%3,l=(k+2)%3;
        float a0=d[j]*v[l],b0=d[l]*v[j];
        float bound=fabsf(d[j])*extent[l]+fabsf(d[l])*extent[j];
        bound+=(fabsf(a0)+fabsf(b0)+bound)*0x1p-20f;
        if(fabsf(a0-b0)>bound)return 0;
    }
    return 1;
}
static int body_outside_reference(const ColTri *t,const float *low,const float *high)
{
    int outside=0;
    for(int axis=0;axis<3;axis++) {
        if(t->v[axis]<low[axis] && t->v[axis+3]<low[axis] && t->v[axis+6]<low[axis]){outside=1;break;}
        if(t->v[axis]>high[axis] && t->v[axis+3]>high[axis] && t->v[axis+6]>high[axis]){outside=1;break;}
    }
    if(!outside)return 0;
    for(int i=0;i<3;i++)if(body_edge_box_reference(t->v+3*i,t->v+3*((i+1)%3),low,high))return 0;
    return 1;
}
