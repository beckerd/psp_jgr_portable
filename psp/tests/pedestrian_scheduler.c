/* Exercise the real kernel dispatch policy with separate CPU RAM and a
   write-back ME cache. This models ownership/publication, not PSP timing. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define JGR_ME_HOST_TEST 1
#include "../src/me_protocol.h"
typedef struct {unsigned next,total,input,output;} Buffer;
static Buffer ram[2],cache[2];static unsigned valid[2],dirty[2],flushes,clock_ticks,retained;
static volatile JgrMeShared mailbox;
static Buffer *read_buffer(unsigned id)
{if(!valid[id]){cache[id]=ram[id];valid[id]=1;}return cache+id;}
static void flush(void)
{
    for(unsigned i=0;i<2;i++){if(dirty[i])ram[i]=cache[i];valid[i]=dirty[i]=0;}
    flushes++;
}
static int invoke(unsigned function,unsigned arg)
{
    Buffer *b=read_buffer(arg);dirty[arg]=1;
    if(function==1){b->output=b->input*3;return (int)b->output;}
    assert(function==2 && mailbox.bg_state==JGR_ME_BG_PENDING);
    b->output+=b->input;b->next++;
    return b->next==b->total;
}
static unsigned tick(void){return ++clock_ticks;}
#define JGR_ME_WORK_CACHE flush
#define JGR_ME_WORK_INVOKE invoke
#define JGR_ME_WORK_CLOCK tick
#include "../src/me_work.h"
static void reset(void)
{memset(valid,0,sizeof valid);memset(dirty,0,sizeof dirty);retained=0;}
static void boot(volatile JgrMeShared *m){(void)m;reset();}
static void submit(unsigned count,unsigned input)
{
    ram[0]=(Buffer){.total=count,.input=input};
    mailbox.bg_func=2;mailbox.bg_param=0;mailbox.bg_chunks=0;mailbox.bg_state=JGR_ME_BG_PENDING;
}
int main(void)
{
    mailbox.init=1;submit(40,7);
    for(unsigned i=0;i<39;i++) {
        assert(jgr_me_work_step(&mailbox,&retained)==2);
        assert(mailbox.bg_state==JGR_ME_BG_PENDING && ram[0].output==0);
    }
    assert(flushes==1); /* preserve hot state across chunks */
    assert(jgr_me_work_step(&mailbox,&retained)==2);
    assert(mailbox.bg_state==JGR_ME_BG_DONE && ram[0].output==280 && mailbox.bg_chunks==40 && flushes==2);
    /* A new request may reuse the exact same address/function. */
    for(unsigned interrupt=0;interrupt<12;interrupt++) {
        submit(12,interrupt+1);
        for(unsigned i=0;i<interrupt;i++)assert(jgr_me_work_step(&mailbox,&retained)==2);
        ram[1]=(Buffer){.input=100+interrupt};mailbox.func=1;mailbox.param=1;mailbox.done=0;mailbox.start=1;
        unsigned chunks=mailbox.bg_chunks;
        assert(jgr_me_work_step(&mailbox,&retained)==1); /* audio always takes priority */
        assert(mailbox.done && ram[1].output==(100+interrupt)*3 && mailbox.bg_chunks==chunks);
        while(mailbox.bg_state==JGR_ME_BG_PENDING)assert(jgr_me_work_step(&mailbox,&retained)==2);
        assert(ram[0].output==12*(interrupt+1) && ram[0].next==12);
    }
    /* A reset may discard unpublished chunks. No result is consumed; the
       caller replays its immutable inputs after the physical fence. */
    for(unsigned interrupted=0;interrupted<12;interrupted++) {
        submit(12,9);
        for(unsigned i=0;i<interrupted;i++)assert(jgr_me_work_step(&mailbox,&retained)==2);
        mailbox.pause_req++;assert(jgr_me_work_step(&mailbox,&retained)==0);
        volatile JgrMeShared *owner=&mailbox;
        assert(jgr_me_kernel_step(&owner,reset,boot));
        assert(mailbox.bg_state==JGR_ME_BG_CANCELLED && ram[0].output==0);
        submit(12,9);while(mailbox.bg_state==JGR_ME_BG_PENDING)jgr_me_work_step(&mailbox,&retained);
        assert(ram[0].output==108);
    }
    puts("ME cache/publication/audio priority checks passed");return 0;
}
