/* Execute the actual cached-material branch. Decode its static packets
   through the recording GU adapter so cached and trimmed draws participate
   in the same ordered visible-triangle/state oracle as SDK draws. */
#define JGR_TEST_STAGE_COMMANDS 1
#define GU_CALL 1
static void sceGuStart(int kind,void *p){(void)kind;(void)p;}
static int sceGuFinish(void){return 0;}
static void sceKernelDcacheWritebackInvalidateRange(const void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
static void ge_submit_call(const void *);
#include "stage_clip_rejection.c"
static void ge_submit_call(const void *p)
{
    const unsigned *words=p;ptrdiff_t word=words-&command_packets[0][0];
    assert(word>=0 && word<(ptrdiff_t)(command_count*STAGE_COMMAND_WORDS));
    unsigned batch=word/STAGE_COMMAND_WORDS,offset=word%STAGE_COMMAND_WORDS;assert(!offset || offset==STAGE_COMMAND_PREFIX_WORDS);
    Stage *s=(Stage *)command_owner;const JgsBatch *b=s->batch+batch;
    if(!offset) {
        sceGuDisable(GU_CULL_FACE);
        if(b->flags&JGS_B_NOTEX)sceGuDisable(GU_TEXTURE_2D);
        else {
            sceGuEnable(GU_TEXTURE_2D);const JgsTex *t=s->tex+b->tex;
            sceGuClutLoad(32,texture_address(s,t,t->off_clut));
            sceGuTexImage(0,t->w,t->h,t->w,texture_address(s,t,t->off_pix));
        }
    }
    sceGuDrawArray(GU_TRIANGLES,VFMT,b->n_idx,stage_batch_indices(s,b),stage_batch_vertices(s,b));
}
