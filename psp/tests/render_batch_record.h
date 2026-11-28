/* Compare emitted geometry and effective GU state, not command count or
   transient addresses. Unused blend/texture state cannot affect a draw. */
#include <stdint.h>
static uint64_t draw_hash;
static unsigned draw_calls,draw_triangles;
static void record_bytes(const void *p,size_t n)
{const unsigned char *b=p;while(n--){draw_hash^=*b++;draw_hash*=UINT64_C(1099511628211);}}
static void record_reset(void)
{
    memset(&gu,0,sizeof gu);memset(gu_bones,0,sizeof gu_bones);
    memset(gu_matrices,0,sizeof gu_matrices);memset(gu_alpha,0,sizeof gu_alpha);
    memset(gu_clut_mode,0,sizeof gu_clut_mode);gu_clut=NULL;gu_clut_blocks=0;
    gu_depthoffset=0;
    memset(gu_uv_offset,0,sizeof gu_uv_offset);gu_used=0;
    memset(gum_matrices,0,sizeof gum_matrices);memset(gum_dirty,0,sizeof gum_dirty);
    gum_mode=GU_MODEL;gum_depth=0;sceGumLoadIdentity();sceGumUpdateMatrix();
    test_gu_calls=test_clut_loads=draw_calls=draw_triangles=0;
    draw_hash=UINT64_C(1469598103934665603);
}
#ifdef JGR_TEST_TRIANGLE_STREAM
static void record_triangle_array(int primitive,int format,int count,const void *indices,const void *vertices)
#else
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
#endif
{
    assert(primitive==GU_TRIANGLES && count%3==0);
    if(!count)return;
#ifdef JGR_TEST_DRAW_CAPTURE
    JGR_TEST_DRAW_CAPTURE(primitive,format,count,indices,vertices);
#endif
#ifdef JGR_TEST_DRAW_OBSERVER
    JGR_TEST_DRAW_OBSERVER(primitive,format,count,indices,vertices);
#endif
    draw_calls++;draw_triangles+=count/3;
    record_bytes(&primitive,sizeof primitive);record_bytes(&format,sizeof format);record_bytes(&count,sizeof count);
    record_bytes(gu.enabled,sizeof gu.enabled);record_bytes(&gu.depthmask,sizeof gu.depthmask);
    record_bytes(&gu_depthoffset,sizeof gu_depthoffset);
    if(gu.enabled[GU_CULL_FACE])record_bytes(&gu.frontface,sizeof gu.frontface);
    if(gu.enabled[GU_BLEND]) {
        record_bytes(&gu.op,sizeof gu.op);record_bytes(&gu.src,sizeof gu.src);record_bytes(&gu.dst,sizeof gu.dst);
        record_bytes(&gu.sf,sizeof gu.sf);record_bytes(&gu.df,sizeof gu.df);
    }
    if(gu.enabled[GU_ALPHA_TEST])record_bytes(gu_alpha,sizeof gu_alpha);
    if(gu.enabled[GU_TEXTURE_2D]) {
        record_bytes(&gu.texmode,sizeof gu.texmode);record_bytes(&gu.texture,sizeof gu.texture);
        record_bytes(&gu.texwidth,sizeof gu.texwidth);record_bytes(&gu.texheight,sizeof gu.texheight);
        record_bytes(&gu.texstride,sizeof gu.texstride);record_bytes(&gu.minfilter,sizeof gu.minfilter);
        record_bytes(&gu.magfilter,sizeof gu.magfilter);record_bytes(gu_uv_offset,sizeof gu_uv_offset);
        record_bytes(&gu.maxmips,sizeof gu.maxmips);record_bytes(&gu.levelmode,sizeof gu.levelmode);
        record_bytes(&gu.levelbias,sizeof gu.levelbias);
        for(int level=1;level<=gu.maxmips;level++) {
            record_bytes(&gu.mipwidth[level],sizeof gu.mipwidth[level]);
            record_bytes(&gu.mipheight[level],sizeof gu.mipheight[level]);
            record_bytes(&gu.mipstride[level],sizeof gu.mipstride[level]);
            record_bytes(&gu.miptexture[level],sizeof gu.miptexture[level]);
        }
        if(gu.texmode==GU_PSM_T8 || gu.texmode==GU_PSM_T4){
            record_bytes(gu_clut_mode,sizeof gu_clut_mode);record_bytes(&gu_clut,sizeof gu_clut);
            record_bytes(&gu_clut_blocks,sizeof gu_clut_blocks);
        }
    }
    record_bytes(gu_matrices,sizeof gu_matrices);
    unsigned stride=24,weight=(format>>9)&3;
    if(weight) {
        assert(weight==1);stride+=((((format>>14)&7)+1+3)&~3u);
        record_bytes(gu_bones,sizeof gu_bones);
    }
    const unsigned char *v=vertices;const unsigned short *idx=indices;
    for(int i=0;i<count;i++)record_bytes(v+(idx ? idx[i]:i)*stride,stride);
}
#ifdef JGR_TEST_TRIANGLE_STREAM
/* Batching may change draw boundaries and indexed/expanded submission, but
   must keep the same ordered triangles and effective material state. */
static unsigned actual_draw_calls;
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(primitive==GU_TRIANGLES && !(format&GU_WEIGHT_8BIT));
    actual_draw_calls++;const unsigned short *ix=indices;const unsigned char *v=vertices;
    for(int i=0;i+2<count;i+=3) {
        unsigned char triangle[3*24];
        for(unsigned k=0;k<3;k++)memcpy(triangle+k*24,v+(ix ? ix[i+k]:(unsigned)i+k)*24,24);
        record_triangle_array(primitive,format&~GU_INDEX_16BIT,3,NULL,triangle);
    }
}
#endif
