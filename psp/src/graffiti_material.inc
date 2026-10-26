/* Local to one uninterrupted city/final paint pass. Preserve object and
   underpaint order while reusing identical adjacent material state. */
#ifndef JGR_GRAFFITI_MATERIAL_INC
#define JGR_GRAFFITI_MATERIAL_INC
typedef struct {
    const unsigned short *image;
    unsigned width,height,flags;
    int live;
} GraffitiMaterial;
static unsigned graffiti_material(GraffitiMaterial *state,const unsigned short *image,
                                  unsigned width,unsigned height,unsigned flags)
{
    unsigned changed=0;
    if(!state->live) {
        sceGuEnable(GU_TEXTURE_2D);sceGuTexMode(GU_PSM_4444,0,0,0);
        sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexFilter(GU_LINEAR,GU_LINEAR);
        sceGuTexWrap(GU_REPEAT,GU_REPEAT);
    }
    if(!state->live || state->image!=image || state->width!=width || state->height!=height) {
        sceGuTexImage(0,width,height,width,image);
        state->image=image;state->width=width;state->height=height;changed|=1;
    }
    if(!state->live || state->flags!=flags) {
        static const int factor[8]={GU_FIX,GU_FIX,GU_OTHER_COLOR,GU_ONE_MINUS_OTHER_COLOR,
            GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,GU_DST_ALPHA,GU_ONE_MINUS_DST_ALPHA};
        unsigned sf=(flags>>13)&7,df=(flags>>16)&7;
        if(flags&8){sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,factor[sf],factor[df],sf==1?0xffffff:0,df==1?0xffffff:0);}
        else sceGuDisable(GU_BLEND);
        sceGuDepthMask(flags&8 ? GU_TRUE:GU_FALSE);
        if(flags&16)sceGuDisable(GU_CULL_FACE);else{sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CCW);}
        state->flags=flags;changed|=2;
    }
    state->live=1;return changed;
}
#endif
