/* Build once from the actual immutable model/root, rather than the broad
   all-motion sphere. Owners choose this gate only while in their bind pose.
   No view decision is retained: each draw tests the current six planes. */
static int prop_bounds_enabled=JGR_PROP_BOUNDS;
static unsigned prop_bounds_work[6];
void chars_prop_bounds_mode(int enabled){prop_bounds_enabled=!!enabled;}
void chars_prop_bounds_totals(unsigned out[6]){memcpy(out,prop_bounds_work,sizeof prop_bounds_work);}
void chars_bind_bound_prepare(const Chars *c,int ci,const float root[16],CharBindBound *out)
{
    *out=(CharBindBound){0};
    if(!c || !c->h || !root || (unsigned)ci>=c->h->n_chars || c->vert_stride<28)return;
    const JgcChar *ch=c->chars+ci;
    if(!ch->nbones || ch->nbones>CHAR_RENDER_MAX_BONES || ch->bone0>=c->h->n_bones ||
       ch->nbones>c->h->n_bones-ch->bone0 || root[12]!=0 || root[13]!=0 || root[14]!=0 || root[15]!=1)return;
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        const JgcBone *bone=c->bones+ch->bone0+bi;
        if(bone->parent>=(int)(ch->bone0+bi) || bone->batch0>c->h->n_batches || bone->nbatch>c->h->n_batches-bone->batch0)return;
    }
    /* Load-time workspace only. Multi-bone breakable scenery needs bounds
       from its closed hierarchy, not the much wider all-animation cubes.
       Keep the original single-bone path allocation-free. */
    float single[1][16] __attribute__((aligned(16)));
    float (*matrices)[16]=ch->nbones==1 ? single:malloc(ch->nbones*sizeof *matrices);
    if(!matrices)return;
    CharSampleCursor sample;chars_sample_prepare(c,ch,-1,0,&sample);
    RenderMathState math;render_math_begin(&math);
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        CharPose pose;float local[16] __attribute__((aligned(16)));
        chars_sample_prepared(&sample,bi,&pose);
        node_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
        int parent=c->bones[ch->bone0+bi].parent-(int)ch->bone0;
        m_mul(matrices[bi],parent>=0 ? matrices[parent]:root,local);
    }
    render_math_end(&math);
    CharBindBound bound={.low={INFINITY,INFINITY,INFINITY},.high={-INFINITY,-INFINITY,-INFINITY}};
    unsigned found=0;
    for(unsigned bi=0;bi<ch->nbones;bi++) {
      const JgcBone *bone=c->bones+ch->bone0+bi;
      for(unsigned j=bone->batch0;j<bone->batch0+bone->nbatch;j++) {
        const JgcBatch *b=c->batch+j;
        if(b->vert_off>c->h->n_verts || b->n_vert>c->h->n_verts-b->vert_off)goto done;
        unsigned pass=b->flags&1u;bound.vertices[pass]+=b->n_vert;bound.triangles[pass]+=b->n_idx/3;
        const unsigned char *v=chars_batch_vertices(c,b);
        for(unsigned k=0;k<b->n_vert;k++) {
            float xyz[3];memcpy(xyz,v+k*c->vert_stride+12,sizeof xyz);
            unsigned short owner;memcpy(&owner,v+k*c->vert_stride+24,sizeof owner);
            const float *m=matrices[owner<ch->nbones ? owner:0];
            for(unsigned axis=0;axis<3;axis++) {
                const float *r=m+axis*4;
                float p=r[0]*xyz[0]+r[1]*xyz[1]+r[2]*xyz[2]+r[3];
                if(!isfinite(p))goto done;
                if(p<bound.low[axis])bound.low[axis]=p;
                if(p>bound.high[axis])bound.high[axis]=p;
            }
            found=1;
        }
      }
    }
    if(!found)goto done;
    for(unsigned axis=0;axis<3;axis++) {
        float pad=.05f+(fabsf(bound.low[axis])+fabsf(bound.high[axis]))*1e-5f;
        bound.low[axis]-=pad;bound.high[axis]+=pad;
        if(!isfinite(bound.low[axis]) || !isfinite(bound.high[axis]))goto done;
    }
    bound.valid=1;*out=bound;
done:
    if(matrices!=single)free(matrices);
}
int chars_bind_bound_visible(const CharBindBound *b,const float planes[6][4],unsigned pass)
{
    if(!prop_bounds_enabled)return 1;
    prop_bounds_work[0]++;
    if(!b || !b->valid || !planes || pass>1){prop_bounds_work[2]++;return 1;}
    for(unsigned p=0;p<6;p++) {
        const float *q=planes[p];float d=q[3],magnitude=fabsf(q[3]);
        for(unsigned axis=0;axis<3;axis++) {
            float v=q[axis]*(q[axis]<0 ? b->low[axis]:b->high[axis]);
            d+=v;magnitude+=fabsf(v);
        }
        prop_bounds_work[3]++;
        if(!isfinite(d) || !isfinite(magnitude))return 1;
        if(d<-(.05f+magnitude*2e-5f)) {
            prop_bounds_work[1]++;prop_bounds_work[4]+=b->vertices[pass];prop_bounds_work[5]+=b->triangles[pass];
            return 0;
        }
    }
    return 1;
}
