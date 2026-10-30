/* Current-draw classifications, never cached camera results. Keep the exact
   expanded vertex stream, triangle order and 192-vertex packet boundaries
   of draw_clipped_material. Only skip clipper operations that cannot change
   its output: all planes accept, or its first rejecting plane rejects all
   three original vertices. Crossing polygons keep the original clipper. */
static int material_classify_enabled=JGR_MATERIAL_CLASSIFY;
static unsigned material_classify_work[6];
void chars_material_classify_mode(int enabled){material_classify_enabled=!!enabled;}
void chars_material_classify_totals(unsigned out[6])
{memcpy(out,material_classify_work,sizeof material_classify_work);}
static unsigned draw_classified_material(const DrawVert *v,const unsigned short *idx,unsigned count,
                                        unsigned vertices,const float planes[6][4],unsigned mask)
{
    /* A unique triangle has no shared classifications to amortize. The
       existing sky code lends its scratch; no allocation or retained key. */
    if(!material_classify_enabled || !idx || !vertices || vertices>sizeof clip_codes || count<=vertices)
        return draw_clipped_material(v,idx,count,planes,mask);
    unsigned vectors=0,stamp=vfpu_profile_clip_begin();
#if CLIP_MATH_VFPU
    RenderMathState state;render_math_begin(&state);
#endif
    memset(clip_codes,0,vertices);
    for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
        for(unsigned i=0;i<vertices;i+=12) {
            unsigned n=vertices-i<12 ? vertices-i:12;
            JgsVert tail[12];const JgsVert *src=(const JgsVert *)(v+i);
            if(n<12){memset(tail,0,sizeof tail);memcpy(tail,src,n*sizeof *tail);src=tail;}
            float distance[12] __attribute__((aligned(16)));
            clip_math_polygon_distances(src,n,planes[p],distance);vectors+=(n+3)/4;
            for(unsigned k=0;k<n;k++) {
                if(!isfinite(distance[k]))clip_codes[i+k]|=64;
                else if(distance[k]<0.f)clip_codes[i+k]|=1u<<p;
            }
        }
    }
    material_classify_work[0]++;material_classify_work[1]+=count/3;material_classify_work[2]+=vertices;
    DrawVert packet[192];unsigned used=0,total=0;
    for(unsigned j=0;j+2<count;j+=3) {
        unsigned a=idx[j],b=idx[j+1],c=idx[j+2];
        unsigned ca=clip_codes[a],cb=clip_codes[b],cc=clip_codes[c],any=ca|cb|cc;
        unsigned first=any&(~any+1u);
        if(!(any&64u) && (ca&cb&cc&first)) {material_classify_work[4]++;continue;}
        JgsVert tri[3],out[27];unsigned n;const JgsVert *result=tri;
        memcpy(tri,v+a,sizeof *tri);memcpy(tri+1,v+b,sizeof *tri);memcpy(tri+2,v+c,sizeof *tri);
        if(!any){n=3;material_classify_work[3]++;}
        else {
            /* All preceding planes accept the unchanged original triangle.
               Keep every later plane: newly intersected vertices can round
               differently from their endpoints. Nonfinite inputs use the
               full reference path, including its rejection semantics. */
            unsigned remaining=(any&64u) ? mask:mask&~(first-1u);
            n=skyclip_triangle_masked_inner(tri,planes,remaining,out,&vectors);
            result=out;material_classify_work[5]++;
        }
        if(used+n>192) {
            ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));
            total+=used;used=0;
        }
        memcpy(packet+used,result,n*sizeof *result);used+=n;
    }
    if(used)ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));
#if CLIP_MATH_VFPU
    render_math_end(&state);
#endif
    vfpu_profile_clip_end(stamp,vectors);return (total+used)/3;
}
