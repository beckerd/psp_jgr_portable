#define STAGE_CLIP_TEST_NO_MAIN 1
#include "stage_screen_cached.c"
int main(void)
{
    unsigned char pixels[128]={0};pixels[70]=8;
    JgsHeader h={.n_tex=1};JgsTex t={.w=16,.h=8};
    JgsBatch batches[3]={{0},{.flags=JGS_B_NOTEX},{0}};
    Stage s={.base=pixels,.h=&h,.tex=&t,.batch=batches};
    stage_palette_prepare(&s);command_owner=&s;command_count=3;
    unsigned original[3][STAGE_COMMAND_WORDS];
    for(unsigned b=0;b<3;b++) {
        for(unsigned j=0;j<STAGE_COMMAND_WORDS;j++)command_packets[b][j]=0x10000000u+b*64+j;
        if(b!=1)command_packets[b][b+3]=0xc4000020u;
    }
    memcpy(original,command_packets,sizeof original);
    for(unsigned iteration=0;iteration<12;iteration++) {
        int enabled=!(iteration&1);unsigned before[3][STAGE_COMMAND_WORDS];
        memcpy(before,command_packets,sizeof before);
        stage_palette_mode(enabled);
        assert(!memcmp(before,command_packets,sizeof before)); /* request cannot touch live GE memory */
        stage_palette_frame_begin();
        for(unsigned b=0;b<3;b++)for(unsigned j=0;j<STAGE_COMMAND_WORDS;j++) {
            unsigned expected=original[b][j];
            if((expected>>24)==0xc4)expected=0xc4000000u|(enabled ? 2:32);
            assert(command_packets[b][j]==expected);
        }
    }
    command_owner=NULL;palette_owner=NULL;
    puts("palette packet checks passed: geometry preserved, writes deferred until fence");
    return 0;
}
