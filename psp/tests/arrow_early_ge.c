/* Native MIPS production arrow path: exact stream and GE framebuffer pairs. */
#include <pspkernel.h>
#include <pspgu.h>
#include <pspgum.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "charanim.h"
#include "gfx.h"
#include "pose_sample.h"
#include "ge_submit.h"
#ifndef JGR_ARROW_COMPARE_GE
#define JGR_ARROW_COMPARE_GE 0
#endif
#ifndef JGR_ARROW_CENTER_GE
#define JGR_ARROW_CENTER_GE 0
#endif
PSP_MODULE_INFO("Arrow early GE check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
#define CHAR_GE_SKINNING 1
#define VFMT (GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_INDEX_16BIT|GU_TRANSFORM_3D)
typedef struct {float u,v;unsigned color;float x,y,z;} DrawVert;
typedef struct {float u,v;unsigned color;float x,y,z;unsigned bone;} SkinVert;
static const float (*background_planes)[4],(*material_planes)[4];
static int recovery_active,spray_hud_lighting,cur_tex;
static float hud_reciprocal_scale=1,hud_depth_shift;
static unsigned bone_uploads,ge_skin_batches,ge_skin_vertices,weighted_vertices,max_weights;
static unsigned hash,calls,errors;
static unsigned list[65536] __attribute__((aligned(64)));
static unsigned short reference[480*272];
static void hash_bytes(const void *p,unsigned n)
{const unsigned char *b=p;while(n--)hash=(hash^*b++)*16777619u;}
static void observed_bone(unsigned index,const float *matrix)
{hash_bytes(matrix,64);ge_submit_bone(index,matrix);}
static void observed_draw(int primitive,int format,int count,const void *indices,const void *vertices)
{
    calls++;hash_bytes(&format,4);hash_bytes(&count,4);
    const unsigned short *ix=indices;const unsigned char *v=vertices;
    for(int i=0;i<count;i++)hash_bytes(v+28*ix[i],28);
    ge_submit_draw(primitive,format,count,indices,vertices);
}
static void m_ident(float *m){memset(m,0,64);m[0]=m[5]=m[10]=m[15]=1;}
static void gu_model(const float *m){ge_submit_model(m);}
static unsigned render_clock(void){return 0;}
static void state_end(void)
{
    sceGuDisable(GU_ALPHA_TEST);sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CW);sceGuDisable(GU_TEXTURE_2D);
    sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();
}
void chars_draw_effect(Chars *c,int model,const float *root,float frame,float opacity)
{errors++;} /* This fixture uses only the validated production arrow bank. */
#define ge_submit_bone observed_bone
#define ge_submit_draw observed_draw
#include "char_arrow.inc"
#undef ge_submit_bone
#undef ge_submit_draw
#include "../src/graffiti_arrow.c"
static void load(Chars *c)
{
    FILE *f=fopen("tagarrows.jgc","rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    c->base=malloc(n);assert(c->base && fread(c->base,1,n,f)==(size_t)n);fclose(f);
    JgcHeader *h=c->h=(void *)c->base;c->chars=(void *)(c->base+h->off_chars);c->bones=(void *)(c->base+h->off_bones);
    c->batch=(void *)(c->base+h->off_batches);c->verts=c->base+h->off_verts;c->idx=(void *)(c->base+h->off_idx);
    c->motions=(void *)(c->base+h->off_motions);c->vert_stride=h->magic[3]=='3'?40:28;
    sceKernelDcacheWritebackAll();
}
static void matrix(int kind,const float *in)
{
    ScePspFMatrix4 m;float *out=(void *)&m;
    for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)out[c*4+r]=in[r*4+c];
    sceGuSetMatrix(kind,&m);
}
int main(void)
{
    FILE *out=fopen("arrow-early-ge-result.txt","wb");if(!out)return 1;fputs("START\n",out);fflush(out);
    Chars c={0};load(&c);assert(arrow_prepare(&c));
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthRange(65535,0);sceGuDepthFunc(GU_GEQUAL);sceGuClearDepth(0);sceGuClearColor(0xff000000);
    sceGuDisable(GU_LIGHTING);sceGuDisable(GU_CLIP_PLANES);sceGuShadeModel(GU_SMOOTH);
    float identity[16];m_ident(identity);matrix(GU_VIEW,identity);matrix(GU_MODEL,identity);
    sceGuFinish();sceGuSync(0,0);
    unsigned frames=0,visible=0;
    for(unsigned tick=0;tick<(JGR_ARROW_CENTER_GE ? 120u:240u);tick++) {
        float proj[16]={1.1f,0,0,0,0,1.7f,0,0,0,0,-1.01f,-16,0,0,-1,0};
        if(tick%3==0){proj[1]=.2f;proj[4]=-.1f;proj[12]=.01f;}
        chars_arrow_projection(proj);
        unsigned camera=JGR_ARROW_CENTER_GE ? tick/2:tick;
        float view[16],pos[3]={sinf(camera*.1f)*200,cosf(camera*.1f)*50,0},scale[3]={1,1,1};
        int angle[3]={(int)camera*31,(int)camera*137,0};chars_local_matrix(view,0,pos,angle,scale);
        unsigned expected_hash=0,expected_calls=0;
        for(unsigned mode=0;mode<(JGR_ARROW_COMPARE_GE ? 8u:JGR_ARROW_CENTER_GE ? 4u:2u);mode++) {
            const unsigned policies[8]={0,1,2,3,3,2,1,0};
            chars_arrow_early_mode(JGR_ARROW_COMPARE_GE ? policies[mode]&1:JGR_ARROW_CENTER_GE ? 0:mode);
            chars_arrow_center_mode(JGR_ARROW_COMPARE_GE ? policies[mode]&2:JGR_ARROW_CENTER_GE && (mode==1 || mode==2));hash=2166136261u;calls=0;
            sceGuStart(GU_DIRECT,list);ge_submit_reset();sceGuClear(GU_COLOR_BUFFER_BIT|GU_DEPTH_BUFFER_BIT);
            matrix(GU_PROJECTION,proj);matrix(GU_VIEW,identity);chars_arrows_begin();
            for(unsigned j=0;j<16;j++) {
                float desc[6]={((int)(j%4)-2)*150.f,((int)(j/4)-2)*70.f,-60-(camera%7)*35.f,
                    j%2 ? -1.f:1.f,.5f+(j%3)*.5f,j%5 ? 1.f:0.f};
                float frame=(tick+j*17)%120+(tick%4)*.25f;unsigned model=(tick+j)%2;
                if(chars_arrow_world_visible(&c,model,desc,view,frame)) {
                    float root[16];
                    if(!chars_arrow_world_billboard(desc,view,root))graffiti_arrow_billboard(desc,NULL,view,root);
                    chars_draw_arrow(&c,model,root,frame);
                }
            }
            chars_arrows_end();unsigned arrow_calls=calls;
            /* A following visible arrow checks scope/state restoration. */
            float root[16];m_ident(root);root[3]=20;root[11]=-120;
            chars_arrows_begin();chars_draw_arrow(&c,0,root,17.75f);chars_arrows_end();
            sceKernelDcacheWritebackAll();sceGuFinish();sceGuSync(0,0);
            if(!mode){expected_hash=hash;expected_calls=calls;}
            unsigned mismatch=hash!=expected_hash || calls!=expected_calls,different=0,nonempty=0;
            const volatile unsigned short *pixels=(void *)0x44000000;
            for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++) {
                unsigned short p=pixels[y*512+x];nonempty+=p!=0;
                if(!mode)reference[y*480+x]=p;else different+=reference[y*480+x]!=p;
            }
            visible+=!!arrow_calls;
            if(mismatch || different)errors++;
            frames++;
            fprintf(out,"FRAME tick=%u mode=%u different=%u stream_mismatch=%u nonempty=%u arrow_calls=%u\n",tick,mode,different,mismatch,nonempty,arrow_calls);fflush(out);
        }
        if(tick==59 || tick==119){forget_arrows(&c);assert(!arrow_cache.bank);} /* Same-address reload. */
    }
    unsigned work[6];chars_arrow_early_totals(work);
    if(JGR_ARROW_CENTER_GE) {
        fprintf(out,"EARLY queries=%u rejected=%u fallback=%u\n",work[0],work[1],work[2]);
        chars_arrow_center_totals(work);
        fprintf(out,"END frames=%u queries=%u hits=%u computed=%u view_changes=%u fallback=%u evictions=%u visible=%u errors=%u\n",frames,work[0],work[1],work[2],work[3],work[4],work[5],visible,errors);
    } else fprintf(out,"END frames=%u queries=%u rejected=%u visible=%u errors=%u\n",frames,work[0],work[1],visible,errors);
    fclose(out);sceGuTerm();sceKernelExitGame();return errors!=0;
}
