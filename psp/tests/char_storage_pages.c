/* Pause controls load the whole JGC3 bank, while maps select model rows.
   Both must survive a heap whose contiguous blocks fit individual batches. */
#include "charanim.h"
#include <pspkernel.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned rejected,limit=4096;
static void *small_block(size_t alignment,size_t size)
{
    if(size>limit){rejected++;return NULL;}
    void *p=NULL;return posix_memalign(&p,alignment,size) ? NULL:p;
}
static int read_char_part(int fd,unsigned char *data,unsigned bytes)
{return !bytes || read(fd,data,bytes)==(ssize_t)bytes ? 0:-3;}
#define memalign small_block
#include "../src/char_storage.inc"

int main(void)
{
    enum { batches=10,vertices=68,indices=900 };
    JgcHeader h={.magic="JGC3",.n_chars=2,.n_bones=2,.n_batches=batches,
        .n_verts=batches*vertices,.n_idx=batches*indices,.off_chars=sizeof h};
    h.off_bones=h.off_chars+2*sizeof(JgcChar);
    h.off_batches=h.off_bones+2*sizeof(JgcBone);
    h.off_verts=h.off_batches+batches*sizeof(JgcBatch);
    h.off_idx=h.off_verts+h.n_verts*40;
    h.off_tex=h.off_motions=h.off_keys=h.off_pix=h.off_idx+h.n_idx*2;
    unsigned char *data=calloc(1,h.off_pix);assert(data);memcpy(data,&h,sizeof h);
    JgcChar *models=(void *)(data+h.off_chars);JgcBone *bones=(void *)(data+h.off_bones);
    JgcBatch *batch=(void *)(data+h.off_batches);
    for(unsigned i=0;i<2;i++){
        models[i].bone0=i;models[i].nbones=1;
        bones[i].batch0=i*batches/2;bones[i].nbatch=batches/2;
    }
    for(unsigned i=0;i<batches;i++){
        batch[i]=(JgcBatch){.vert_off=i*vertices,.idx_off=i*indices,.n_vert=vertices,.n_idx=indices};
        memset(data+h.off_verts+i*vertices*40,i+1,vertices*40);
        unsigned short *idx=(void *)(data+h.off_idx+2*i*indices);
        for(unsigned j=0;j<indices;j++)idx[j]=(j+i)%vertices;
    }
    FILE *f=tmpfile();assert(f && fwrite(data,1,h.off_pix,f)==h.off_pix && !fflush(f));
    for(unsigned mask=0;mask<3;mask++){
        Chars c={0};rejected=0;
        assert(!read_char_pages(&c,fileno(f),&h,h.off_pix,mask,NULL,0) && rejected);
        for(unsigned i=0;i<batches;i++){
            int enabled=!mask || (mask&(1u<<(i/(batches/2))));
            if(!enabled){assert(!c.batch[i].n_idx && !c.geometry[i].vertices);continue;}
            assert(!memcmp(c.geometry[i].vertices,data+h.off_verts+40*batch[i].vert_off,40*vertices));
            assert(!memcmp(c.geometry[i].indices,data+h.off_idx+2*batch[i].idx_off,2*indices));
        }
        release_char_pages(&c);free(c.base);
    }
    /* A single over-budget batch still reports an ordinary allocation error. */
    limit=2048;Chars c={0};
    assert(read_char_pages(&c,fileno(f),&h,h.off_pix,0,NULL,0)==-2);
    release_char_pages(&c);free(c.base);fclose(f);free(data);
    puts("Fragmented pause bank storage checks passed");
}
