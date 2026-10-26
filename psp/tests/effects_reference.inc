/* Pre-optimization arrow path: independent equivalence oracle. */
static int arrow_visible_reference(unsigned model,float mats[2][16])
{
    if(!arrow_planes_valid)return 1;
    float lo[3],hi[3];
    for(unsigned b=0;b<2;b++)for(unsigned a=0;a<3;a++) {
        const float *bounds=arrow_cache.bounds[model][b],*m=mats[b];
        float x=m[a*5]*bounds[a]+m[a*4+3],y=m[a*5]*bounds[a+3]+m[a*4+3];
        if(!isfinite(x) || !isfinite(y))return 1;
        if(x>y){float t=x;x=y;y=t;}
        if(!b || x<lo[a])lo[a]=x;
        if(!b || y>hi[a])hi[a]=y;
    }
    for(unsigned p=0;p<6;p++) {
        const float *q=arrow_planes[p];float d=q[3],pad=.001f;
        for(unsigned a=0;a<3;a++) {
            float far=q[a]*(q[a]<0 ? lo[a]:hi[a]);d+=far;
            pad+=fabsf(q[a])*.25f+fabsf(far)*1e-5f;
        }
        if(isfinite(d) && d < -pad)return 0;
    }
    return 1;
}
void arrow_draw_reference(Chars *c,int model,const float *root,float frame)
{
    arrow_totals.requests++;
    if(!arrow_enabled || (unsigned)model>=2 || !isfinite(frame) || background_planes || material_planes ||
       recovery_active || spray_hud_lighting || hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f || !arrow_prepare(c))goto reference;
    for(unsigned r=0;r<4;r++)for(unsigned k=0;k<4;k++)
        if(!isfinite(root[r*4+k]) || (r!=k && k!=3 && root[r*4+k]!=0.f))goto reference;
    if(root[15]!=1.f)goto reference;
    float mats[2][16];arrow_matrices(mats,root,arrow_pose(c,model,frame));
    if(!arrow_visible_reference(model,mats)){arrow_totals.culled++;return;}
    if(!arrow_state) {
        float identity[16];m_ident(identity);gu_model(identity);
        sceGuEnable(GU_DEPTH_TEST);sceGuDisable(GU_ALPHA_TEST);sceGuDisable(GU_BLEND);
        sceGuDepthMask(GU_FALSE);sceGuDisable(GU_TEXTURE_2D);cur_tex=-1;arrow_state=1;
    }
    for(unsigned bi=0;bi<2;bi++) {
        const JgcBatch *b=c->batch+model*2+bi;
        if(!bi)sceGuDisable(GU_CULL_FACE);
        else {sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CCW);}
#if CHAR_GE_SKINNING
        /* Identical one-weight format and arithmetic to the general path.
           Immutable vertices are published once per bank, never per arrow. */
        ge_submit_bone(0,mats[bi]);bone_uploads++;
        ge_submit_draw(GU_TRIANGLES,VFMT|GU_WEIGHT_8BIT|GU_WEIGHTS(1),b->n_idx,
            chars_batch_indices(c,b),arrow_cache.vertices[model][bi]);
        c->drawn_tris+=b->n_idx/3;ge_skin_batches++;ge_skin_vertices+=b->n_vert;
        weighted_vertices+=b->n_vert;if(max_weights<1)max_weights=1;
#else
        draw_skin(c,b,skin_batch(c,c->chars+model,b,mats),chars_batch_indices(c,b));
#endif
        arrow_totals.draw_calls++;
    }
    arrow_totals.drawn++;return;
reference:
    chars_draw_effect(c,model,root,frame,1.f);arrow_state=0;
    arrow_totals.reference++;arrow_totals.drawn++;arrow_totals.draw_calls+=2;
}
void billboard_reference(const float descriptor[6],const float parent[16],const float view[16],float root[16])
{
    float combined[16];const float *v=view;
    if(parent) {
        for(int r=0;r<4;r++)for(int c=0;c<4;c++) {
            double sum=(double)view[r*4]*parent[c];
            for(int k=1;k<4;k++)sum+=(double)view[r*4+k]*parent[k*4+c];
            combined[r*4+c]=(float)sum;
        }
        v=combined;
    }
    memset(root,0,64);root[15]=1;
    for(int r=0;r<3;r++) {
        double sum=(double)v[r*4]*descriptor[0];sum+=(double)v[r*4+1]*descriptor[1];
        sum+=(double)v[r*4+2]*descriptor[2];sum+=v[r*4+3];root[r*4+3]=(float)sum;
        /* 28094c removes rotation but retains translation. Ninja's
           (sx,-sy,-sz) and conversion to PSP camera space cancel signs. */
        root[r*5]=descriptor[3+r];
    }
}

