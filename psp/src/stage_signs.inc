typedef struct {unsigned short object,batch,first,count;} StageSignRange;
#include "stage_sign_depth_data.inc"

/* Replay only certified pink lettering panels after the opaque city.
   JVO loading has already checked the complete resident-geometry hash.
   Reuse its owner/key and visibility; do not change the city's decal or
   culling policies. At most 36 triangles, with no reads or heap work. */
static void stage_draw_signs(Stage *s,const float planes[6][4],const signed char *visibility,
                             const signed char *batch_visibility,int cullmode)
{
    if(visibility_owner!=s->base ||
       ((const StageVisibilityHeader *)visibility_arena)->key!=stage_sign_key)return;
    int texture=-1,started=0;
    for(unsigned i=0;i<sizeof stage_sign_ranges/sizeof *stage_sign_ranges;i++) {
        const StageSignRange *r=stage_sign_ranges+i;
        int mask=visibility[r->object];
        if(mask<0 || batch_visibility[r->batch]<0)continue;
        const JgsBatch *b=s->batch+r->batch;
        if(!started) {
            sceGuEnable(GU_TEXTURE_2D);sceGuEnable(GU_CULL_FACE);
            /* These panels face the street with CCW winding. The city's
               two-sided pass hid the old replay's incorrect CW choice. */
            sceGuFrontFace(cullmode==2 ? GU_CW:GU_CCW);
            sceGuDepthOffset(GE_SIGN_DEPTH_BIAS);sceGuDepthMask(GU_TRUE);started=1;
        }
        if(texture!=b->tex){bind_tex(s,b->tex);texture=b->tex;}
        const JgsVert *v=stage_batch_vertices(s,b);
        const unsigned short *ix=stage_batch_indices(s,b)+r->first;
        if(!mask){draw_indexed(s,v,ix,r->count);continue;}
        for(unsigned j=0;j<r->count;j+=3) {
            JgsVert tri[3]={v[ix[j]],v[ix[j+1]],v[ix[j+2]]},out[27];
            unsigned n=skyclip_triangle(tri,planes,out);
            if(n)draw_clipped(s,out,n);
        }
    }
    if(started){
        sceGuDepthOffset(0);sceGuDepthMask(GU_FALSE);
        sceGuFrontFace(cullmode==2 ? GU_CCW:GU_CW);
    }
}
