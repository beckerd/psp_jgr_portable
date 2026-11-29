#include <assert.h>
#include <stdio.h>
#include "grind_piece_cache.h"

int main(void)
{
    GrindPieceCache *cache=grind_piece_cache_create();
    assert(cache && GRIND_PIECE_CACHE_BYTES<=40*1024);
    unsigned char a[64][24],b[64][24],out[64][24];
    memset(a,17,sizeof a);memset(b,83,sizeof b);
    JgcBatch batches[80]={0};
    for(unsigned i=0;i<80;i++){batches[i].vert_off=i*7;batches[i].n_vert=64;}
    JgcHeader header={.n_batches=80};JgcChar model={.nbones=2};
    struct {unsigned offsets[81];unsigned short owners[3];} table={.owners={1,0,1}};
    table.offsets[1]=1;table.offsets[2]=3;
    Chars bank={.h=&header,.batch=batches,.batch_owner_offsets=table.offsets,.vert_stride=40};
    assert(grind_piece_owner(&bank,&model,batches)==1);
    assert(grind_piece_owner(&bank,&model,batches+1)==-1);
    batches[0].flags=2u<<12;assert(grind_piece_owner(&bank,&model,batches)==-1);
    batches[0].flags=2048;assert(grind_piece_owner(&bank,&model,batches)==-1);
    batches[0].flags=8;
    float matrix[16]={1,0,0,3,0,1,0,4,0,0,1,5,0,0,0,1};
    CharLight light={.diffuse=1},changed={.diffuse=.75f};
    grind_piece_store(cache,3,batches,matrix,&light,a);
    assert(grind_piece_read(cache,3,batches,matrix,&light,out) && !memcmp(out,a,sizeof a));
    memset(out,4,sizeof out); /* the downstream clipper owns its copy */
    assert(!grind_piece_read(cache,4,batches,matrix,&light,out));
    assert(!grind_piece_read(cache,3,batches,matrix,&changed,out));
    assert(!grind_piece_read(cache,3,batches,matrix,NULL,out));
    matrix[7]+=1;
    assert(!grind_piece_read(cache,3,batches,matrix,&light,out));
    grind_piece_store(cache,3,batches,matrix,NULL,b);
    assert(grind_piece_read(cache,3,batches,matrix,NULL,out) && !memcmp(out,b,sizeof b));
    /* Force both byte-ring wrap and set eviction. No unrelated result can
       acquire the previous piece's key when its geometry is overwritten. */
    for(unsigned i=0;i<80;i++){
        memset(b,(int)i,sizeof b);grind_piece_store(cache,i%31,batches+i,matrix,&light,b);
        for(unsigned j=0;j<=i;j++)if(grind_piece_read(cache,j%31,batches+j,matrix,&light,out))
            for(unsigned k=0;k<sizeof out;k++)assert(((unsigned char *)out)[k]==j);
    }
    assert(!grind_piece_read(cache,3,batches,matrix,NULL,out));
    cache->cursor=UINT32_MAX-3;
    grind_piece_store(cache,7,batches+1,matrix,&light,a);
    assert(grind_piece_read(cache,7,batches+1,matrix,&light,out) && !memcmp(out,a,sizeof a));
    assert(!grind_piece_read(cache,17,batches+79,matrix,&light,out));
    free(cache);
    puts("Grind rigid-piece world geometry, lighting and bounded eviction checks passed");
    return 0;
}
