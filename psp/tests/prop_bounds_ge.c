/* Production bind-bound construction/query on PSP, with real prop banks.
   Reference always clips every source triangle; candidate may reject the
   owner before preparing its vertices. Compare exact output and GE pixels. */
#include <pspkernel.h>
#include <pspgu.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "charanim.h"
#include "pose_sample.h"
#include "render_math.h"
#include "skyclip.h"
PSP_MODULE_INFO("Prop bounds GE check",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
#include "char_bind_bound.inc"
static unsigned list[65536] __attribute__((aligned(64)));
static unsigned short reference[480*272];
static unsigned hash,calls;
static void load(Chars *c,const char *name)
{
    FILE *f=fopen(name,"rb");if(!f)sceKernelExitGame();fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
    c->base=malloc(bytes);if(!c->base || fread(c->base,1,bytes,f)!=(size_t)bytes)sceKernelExitGame();fclose(f);
    JgcHeader *h=c->h=(void *)c->base;c->chars=(void *)(c->base+h->off_chars);c->bones=(void *)(c->base+h->off_bones);
    c->batch=(void *)(c->base+h->off_batches);c->verts=c->base+h->off_verts;c->idx=(void *)(c->base+h->off_idx);
    c->motions=(void *)(c->base+h->off_motions);c->vert_stride=h->magic[3]=='3'?40:28;
}
static void draw_reference(const Chars *c,unsigned ci,const float root[16],const float planes[6][4])
{
    const JgcChar *ch=c->chars+ci;const JgcBone *bone=c->bones+ch->bone0;
    CharSampleCursor sample;CharPose pose;chars_sample_prepare(c,ch,-1,0,&sample);chars_sample_prepared(&sample,0,&pose);
    float local[16] __attribute__((aligned(16))),m[16] __attribute__((aligned(16)));
    RenderMathState math;render_math_begin(&math);chars_local_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
    render_affine_multiply(m,root,local);render_math_end(&math);
    for(unsigned i=bone->batch0;i<bone->batch0+bone->nbatch;i++) {
        const JgcBatch *b=c->batch+i;const unsigned char *v=chars_batch_vertices(c,b);const unsigned short *ix=chars_batch_indices(c,b);
        for(unsigned j=0;j+2<b->n_idx;j+=3) {
            JgsVert tri[3],out[27];
            for(unsigned k=0;k<3;k++) {
                memcpy(tri+k,v+ix[j+k]*c->vert_stride,sizeof *tri);JgsVert *p=tri+k;float x=p->x,y=p->y,z=p->z;
                p->x=m[0]*x+m[1]*y+m[2]*z+m[3];p->y=m[4]*x+m[5]*y+m[6]*z+m[7];p->z=m[8]*x+m[9]*y+m[10]*z+m[11];
                p->color=(p->color&0xffffffu)|0x80000000u;
            }
            unsigned count=skyclip_triangle(tri,planes,out);if(!count)continue;
            calls++;hash=(hash^count)*16777619u;const unsigned char *bytes=(const void *)out;
            for(unsigned k=0;k<count*sizeof *out;k++)hash=(hash^bytes[k])*16777619u;
            void *memory=sceGuGetMemory(count*sizeof *out);memcpy(memory,out,count*sizeof *out);
            sceGuDrawArray(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_TRANSFORM_3D,count,NULL,memory);
        }
    }
}
int main(void)
{
    FILE *out=fopen("prop-bounds-ge-result.txt","wb");if(!out)return 1;fputs("START\n",out);fflush(out);
    sceGuInit();sceGuStart(GU_DIRECT,list);sceGuDrawBuffer(GU_PSM_5650,0,512);sceGuDispBuffer(480,272,(void *)0x44000,512);sceGuDepthBuffer((void *)0x88000,512);
    sceGuOffset(1808,1912);sceGuViewport(2048,2048,480,272);sceGuScissor(0,0,480,272);sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);sceGuDisable(GU_CULL_FACE);sceGuDisable(GU_TEXTURE_2D);sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);
    const ScePspFMatrix4 identity={{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}};
    sceGuSetMatrix(GU_PROJECTION,&identity);sceGuSetMatrix(GU_VIEW,&identity);sceGuSetMatrix(GU_MODEL,&identity);
    sceGuClearColor(0xff000000);sceGuFinish();sceGuSync(0,0);
    unsigned frames=0,errors=0,culled=0,visible=0;
    for(unsigned bank=0;bank<2;bank++) {
        Chars c={0};load(&c,bank ? "shibuya_doors.jgc":"shibuya_gates.jgc");
        for(unsigned ci=0;ci<c.h->n_chars;ci++)for(unsigned view=0;view<24;view++) {
            float root[16],pos[3]={((int)(view%6)-2)*1.3f,-.2f,0},scale[3]={view&1 ? -.02f:.02f,.02f,.02f};
            int angles[3]={0,(int)(view/6)*8192,0};chars_local_matrix(root,0,pos,angles,scale);
            float planes[6][4]={{1,0,0,.95f},{-1,0,0,.95f},{0,1,0,.95f},{0,-1,0,.95f},{0,0,1,.95f},{0,0,-1,.95f}};
            if(view%3==0)planes[0][1]=.15f;
            CharBindBound bound;chars_bind_bound_prepare(&c,ci,root,&bound);if(!bound.valid){errors++;continue;}
            unsigned expected_hash=0,expected_calls=0;
            for(unsigned mode=0;mode<2;mode++) {
                chars_prop_bounds_mode(mode);hash=2166136261u;calls=0;
                sceGuStart(GU_DIRECT,list);sceGuClear(GU_COLOR_BUFFER_BIT);
                int keep=chars_bind_bound_visible(&bound,planes,0);if(keep)draw_reference(&c,ci,root,planes);
                if(mode && !keep)culled++;
                sceKernelDcacheWritebackAll();sceGuFinish();sceGuSync(0,0);
                if(!mode){expected_hash=hash;expected_calls=calls;}
                unsigned mismatch=hash!=expected_hash || calls!=expected_calls,different=0,nonempty=0;
                const volatile unsigned short *pixels=(void *)0x44000000;
                for(unsigned y=0;y<272;y++)for(unsigned x=0;x<480;x++) {
                    unsigned short p=pixels[y*512+x];nonempty+=p!=0;
                    if(!mode)reference[y*480+x]=p;else different+=reference[y*480+x]!=p;
                }
                if(mode && nonempty)visible++;
                if(mismatch || different)errors++;frames++;
                fprintf(out,"FRAME bank=%u model=%u view=%u mode=%u different=%u stream_mismatch=%u nonempty=%u\n",bank,ci,view,mode,different,mismatch,nonempty);fflush(out);
            }
        }
        free(c.base);
    }
    fprintf(out,"END frames=%u culled=%u visible=%u errors=%u\n",frames,culled,visible,errors);fclose(out);sceGuTerm();sceKernelExitGame();return errors!=0;
}
