/* Exact emitted-geometry oracle, including triangle order and far-cap winding. */
typedef struct {float vertex[96][3];unsigned count;} ShadowClipOutput;
static void shadow_clip_collect(void *context,const float triangle[3][3])
{
    ShadowClipOutput *out=context;assert(out->count+3<=96);
    memcpy(out->vertex+out->count,triangle,36);out->count+=3;
}
static void shadow_clip_check_triangle(const ShadowClip *c,const float triangle[3][3])
{
    ShadowClipOutput expected={0},actual={0};
    reference_shadow_clip_triangle(c,triangle,shadow_clip_collect,&expected);
    shadow_clip_triangle(c,triangle,shadow_clip_collect,&actual);
    assert(expected.count==actual.count);
    assert(!memcmp(expected.vertex,actual.vertex,expected.count*12));
}
