/* The arrow's first bone has only position/scale keys; the child is fixed.
   Each coordinate is linear between keys before float rounding. A padded
   envelope of every endpoint therefore covers fractional/wrapped phases.
   Storage stays inside the existing 4 KiB arrow workspace. */
static int arrow_early_enabled=JGR_ARROW_EARLY;
static unsigned arrow_early_work[6]; /* queries, rejected, fallback, planes, avoided dots, avoided matrices */
void chars_arrow_early_mode(int enabled){arrow_early_enabled=!!enabled;}
void chars_arrow_early_totals(unsigned out[6]){memcpy(out,arrow_early_work,sizeof arrow_early_work);}
static int arrow_envelope_prepare(Chars *c)
{
    if(arrow_cache.envelope_status)return arrow_cache.envelope_status>0;
    arrow_cache.envelope_status=-1;
    float extent[2][3]={{0}},root[16];m_ident(root);
    for(unsigned model=0;model<2;model++)for(unsigned frame=0;frame<120;frame++) {
        ArrowPose pose={0};CharSampleCursor cursor;float mats[2][16];
        chars_sample_prepare(c,c->chars+model,model,(float)frame,&cursor);
        for(unsigned b=0;b<2;b++) {
            CharPose sample;float local[16];chars_sample_prepared(&cursor,b,&sample);
            chars_local_matrix(local,sample.ev,sample.pos,sample.ang,sample.scl);
            for(unsigned a=0;a<3;a++){pose.local[b][a]=local[a*5];pose.local[b][a+3]=local[a*4+3];}
        }
        arrow_matrices(mats,root,&pose);
        for(unsigned b=0;b<2;b++)for(unsigned a=0;a<3;a++)for(unsigned end=0;end<2;end++) {
            float value=fabsf(mats[b][a*5]*arrow_cache.bounds[model][b][a+end*3]+mats[b][a*4+3]);
            if(!isfinite(value))return 0;
            if(value>extent[model][a])extent[model][a]=value;
        }
    }
    for(unsigned m=0;m<2;m++)for(unsigned a=0;a<3;a++) {
        float radius=.25f+extent[m][a]*1.0001f;if(!isfinite(radius))return 0;
        arrow_cache.envelope[m][a]=radius;
    }
    arrow_cache.envelope_status=1;return 1;
}
int chars_arrow_world_visible(Chars *c,int model,const float descriptor[6],const float view[16],float frame)
{
    if(!arrow_early_enabled)return 1;
    arrow_early_work[0]++;
    if(!c || !c->h || !descriptor || !view || !arrow_enabled || !arrow_planes_valid ||
       (unsigned)model>=2 || !isfinite(frame) || background_planes || material_planes ||
       recovery_active || spray_hud_lighting || hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f ||
       !arrow_prepare(c) || !arrow_envelope_prepare(c))goto fallback;
    for(unsigned i=0;i<6;i++)if(!isfinite(descriptor[i]))goto fallback;
    float center[3],extent[3];
    for(unsigned a=0;a<3;a++) {
        const float *v=view+a*4;float sum=v[3],magnitude=fabsf(v[3]);
        for(unsigned k=0;k<3;k++){float term=v[k]*descriptor[k];sum+=term;magnitude+=fabsf(term);}
        if(!isfinite(sum) || !isfinite(magnitude))goto fallback;
        center[a]=sum;
        /* Only rejection uses these cheap single-precision dots. The
           original double-precision billboard remains untouched for every
           survivor. The error allowance covers both evaluation orders. */
        extent[a]=fabsf(descriptor[3+a])*arrow_cache.envelope[model][a]+.01f+magnitude*2e-5f;
        if(!isfinite(extent[a]))goto fallback;
    }
    for(unsigned p=0;p<6;p++) {
        const float *q=arrow_planes[p];float distance=q[3],pad=.001f;
        for(unsigned a=0;a<3;a++)if(arrow_plane_axes[p]&(1u<<a)) {
            float term=q[a]*center[a]+fabsf(q[a])*extent[a];distance+=term;
            pad+=arrow_plane_pad[p][a]+fabsf(term)*2e-5f;
        }
        arrow_early_work[3]++;
        if(!isfinite(distance) || !isfinite(pad))goto fallback;
        if(distance < -pad) {
            arrow_early_work[1]++;arrow_early_work[4]+=3;arrow_early_work[5]+=2;
            arrow_totals.requests++;arrow_totals.culled++;return 0;
        }
    }
    return 1;
fallback:
    arrow_early_work[2]++;return 1;
}
