/* Texture experiment only. Apart from the explicit native-path control,
   the adapter is active in every sweep window:
   qualified opaque batches use ordinary material binding + the existing
   cached geometry packet. This avoids changing CPU paths between baseline
   and texture-off, or mutating cached packets still being read by the GE.
   Alpha textures, alpha passes, water, untextured batches and later props
   retain their normal rendering. No per-batch clock reads. */
#if JGR_GPU_FOCUS
#include "render_isolation.h"
extern int stage_flat;
static struct {
    const Stage *owner;const unsigned char *base;
    unsigned mode,drawing,eligible,triangles,disabled;
} gpu_city;
static int stage_gpu_texture_eligible(const Stage *s,const JgsBatch *b)
{
    return gpu_city.drawing && gpu_city.mode!=ISO_CITY_NATIVE && gpu_city.owner==s && gpu_city.base==s->base &&
        !stage_flat && b->n_idx && !(b->flags&(JGS_B_ALPHA|JGS_B_NOTEX)) &&
        b->tex<s->h->n_tex && !(s->tex[b->tex].flags&JGS_TEX_ALPHA) &&
        !stage_batch_alpha(s,b) && !stage_water_texture(s,b->tex);
}
typedef struct {unsigned active;} GpuTextureScope;
static GpuTextureScope stage_gpu_texture_begin(const Stage *s,const JgsBatch *b)
{
    GpuTextureScope scope={stage_gpu_texture_eligible(s,b)};
    if(scope.active) {
        gpu_city.eligible++;gpu_city.triangles+=b->n_idx/3;
        if(gpu_city.mode==ISO_CITY_TEXTURE){sceGuDisable(GU_TEXTURE_2D);gpu_city.disabled++;}
        else sceGuEnable(GU_TEXTURE_2D);
    }
    return scope;
}
static void stage_gpu_texture_end(GpuTextureScope *scope)
{if(scope->active)sceGuEnable(GU_TEXTURE_2D);}
#define GPU_TEXTURE_SCOPE(s,b) GpuTextureScope gpu_texture_scope __attribute__((cleanup(stage_gpu_texture_end)))=stage_gpu_texture_begin(s,b)
#else
#define stage_gpu_texture_eligible(s,b) 0
#define GPU_TEXTURE_SCOPE(s,b) ((void)0)
#endif
