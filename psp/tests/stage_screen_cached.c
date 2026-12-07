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
#ifdef STAGE_COMMAND_TEST_CAPTURE
#include "stage_mesh_reduce.c"
#else
#include "stage_clip_rejection.c"
#endif
static void ge_submit_call(const void *p)
{
    const unsigned *words=p;
    uintptr_t address=(uintptr_t)p,begin=(uintptr_t)city_chain_cache.words;
    if(address>=begin && address<begin+sizeof city_chain_cache.words) {
        unsigned offset=(unsigned)((address-begin)/4),found=0;
        for(unsigned k=0;k<city_chain_cache.runs;k++) {
            const StageChainRun *r=city_chain_cache.run+k;
            if(offset!=r->word && offset!=r->word+r->first_words)continue;
            found=1;unsigned cursor=offset;int previous=-1;
            for(unsigned i=0;i<r->count;i++) {
                unsigned index=city_chain_cache.snapshot[r->first+i].index;
                const JgsBatch *b=command_owner->batch+index;
                int target=stage_sampler_key(command_owner,b);
                unsigned skip=i ? target==previous:offset!=r->word;
                unsigned prefix=skip ? 0:(i && stage_sampler_only(command_owner,previous,target) ? 1:STAGE_COMMAND_PREFIX_WORDS);
                unsigned count=prefix+STAGE_COMMAND_WORDS-STAGE_COMMAND_PREFIX_WORDS-1;
                const unsigned *packet=command_packets[index]+(prefix==STAGE_COMMAND_PREFIX_WORDS ? 0:STAGE_COMMAND_PREFIX_WORDS);
                if(prefix==1) {
                    unsigned wrap=city_chain_cache.words[cursor++];count--;
                    assert(wrap==stage_sampler_word(stage_sampler_mode(command_owner,b)));
                    sceGuTexWrap(wrap&1,(wrap>>8)&1);
                }
                assert(cursor+count<city_chain_cache.used);
                assert(!memcmp(city_chain_cache.words+cursor,packet,count*4));cursor+=count;
                ge_submit_call(packet);previous=target;
            }
            assert(city_chain_cache.words[cursor]==0x0b000000u);break;
        }
        assert(found);return;
    }
    ptrdiff_t word=words-&command_packets[0][0];
    assert(word>=0 && word<(ptrdiff_t)(command_count*STAGE_COMMAND_WORDS));
    unsigned batch=word/STAGE_COMMAND_WORDS,offset=word%STAGE_COMMAND_WORDS;assert(!offset || offset==STAGE_COMMAND_PREFIX_WORDS);
    Stage *s=(Stage *)command_owner;const JgsBatch *b=s->batch+batch;
    if(city_light_active){
        assert(gu.enabled[GU_LIGHTING]==stage_kogane_batch_lit(batch));
        assert(city_batch_diffuse==stage_kogane_diffuse(s,batch));
    }
    if(!offset) {
        sceGuDisable(GU_CULL_FACE);
        if(b->flags&JGS_B_NOTEX)sceGuDisable(GU_TEXTURE_2D);
        else {
            if(stage_sampler_owner==s) {
                int wrapped=0;
                for(unsigned i=0;i<STAGE_COMMAND_PREFIX_WORDS;i++)if(words[i]>>24==0xc7) {
                    sceGuTexWrap(words[i]&1,(words[i]>>8)&1);wrapped++;
                }
                assert(wrapped==1);
            }
            sceGuEnable(GU_TEXTURE_2D);const JgsTex *t=s->tex+b->tex;
            sceGuClutLoad(stage_palette_count(s,b->tex),texture_address(s,t,t->off_clut));
            sceGuTexImage(0,t->w,t->h,t->w,texture_address(s,t,t->off_pix));
        }
    }
    sceGuDrawArray(GU_TRIANGLES,VFMT,b->n_idx,stage_batch_indices(s,b),stage_batch_vertices(s,b));
}
