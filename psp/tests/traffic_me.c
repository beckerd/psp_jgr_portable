/* Reference world vs isolated ME computation, with the real collision owner.
   Transport faults deliberately retain a partially written job until fenced. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "traffic_me.h"
static unsigned prepared,invalidated,last_prepared,delay_calls;
static int gameplay=1;
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));prepared++;last_prepared=n;}
static void sceKernelDcacheInvalidateRange(void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));invalidated++;}
static void sceKernelDelayThread(unsigned us){assert(!gameplay && us==50);delay_calls++;}
#define JGR_FPS_LOGGING 1
#define __PSP__ 1
#include "../src/traffic_me.c"
#undef __PSP__
static int online=1,reset,refuse_once,fake_state,cancel_requested;
static unsigned sequence,fake_ticket,worker_chunks;
static unsigned prepared_surfaces,spilled_surfaces,prepared_grips,checked_ticks;
static unsigned used_me,used_cpu,late_jobs,ahead_hits,stale_jobs,detail_misses;
static int (*worker)(int);
void fps_profile_traffic(unsigned wait,unsigned jobs,unsigned fallbacks,unsigned details,unsigned late,unsigned prefetched,unsigned stale)
{
    assert(!wait);used_me+=jobs;used_cpu+=fallbacks;detail_misses+=details;
    late_jobs+=late;ahead_hits+=prefetched;stale_jobs+=stale;
}
unsigned me_queue_begin(int (*chunk)(int),int arg)
{
    assert(!fake_state && !arg);if(!online)return 0;
    worker=chunk;fake_state=1;cancel_requested=0;worker_chunks=0;return fake_ticket=++sequence;
}
static void advance(void)
{
    assert(fake_state==1);
    if(cancel_requested){fake_state=3;return;}
    worker_chunks++;if(worker(0))fake_state=2;
    assert(worker_chunks<=5*PATHWORLD_CAPACITY);
}
int me_queue_poll(unsigned id,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    assert(id==fake_ticket);
    if(reset){reset=0;fake_state=3;}
    if(fake_state==1)return -1;
    int complete=fake_state==2;fake_state=0;
    if(complete)for(unsigned i=0;i<job.count;i++) {
        const TrafficMeObject *o=job.objects+i;
        prepared_surfaces+=o->surface_ready;prepared_grips+=o->grip_valid;
        spilled_surfaces+=o->integrate && o->detail && o->ntri && !o->surface_ready;
    }
    *chunks=worker_chunks;*ticks=worker_chunks*100;*maximum=100;return complete;
}
void me_queue_cancel(unsigned id)
{assert(id==fake_ticket);if(fake_state==1)cancel_requested=1;}
int me_queue_wait(unsigned id,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    assert(!gameplay && id==fake_ticket); /* no blocking gameplay handoff */
    if(refuse_once){refuse_once=0;return -1;}
    while(fake_state==1)advance();return me_queue_poll(id,chunks,ticks,maximum);
}
static float fsca[32768];
float player_fsca_sin(int angle)
{unsigned a=(unsigned)angle&65535;return a>=32768 ? -fsca[a&32767]:fsca[a];}
typedef struct {unsigned count,tick,sound,events[4096],created,deleted;} Events;
static void record(Events *e,unsigned a,unsigned b,unsigned c)
{assert(e->count+3<=4096);e->events[e->count++]=a;e->events[e->count++]=b;e->events[e->count++]=c;}
static void input(void *ctx,const PathInstance *p,PathObjectInput *in)
{
    Events *e=ctx;in->sound_blocked=e->tick%7==0;in->sound_finished=e->tick%5==0;
    PathObject copy=p->task;
    if(!p->task.sound && (pathobject_tick(&copy,in)&PATH_SOUND_CREATE)) {
        e->sound++;e->created++;in->sound_created=e->sound%3 ? e->sound:0;
        record(e,101,p->task.handle,in->sound_created);
    }
}
static void output(void *ctx,const PathInstance *p,unsigned events,unsigned sound)
{Events *e=ctx;if(events&PATH_SOUND_DELETE)e->deleted++;record(e,events,p->task.handle,sound);}
static void released(void *ctx,unsigned event,unsigned handle){record(ctx,102,event,handle);}
static void *read_file(const char *name,size_t *length)
{
    FILE *f=fopen(name,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>0);rewind(f);
    void *p=malloc(n);assert(p && fread(p,1,n,f)==(size_t)n);fclose(f);*length=n;return p;
}
static void word(unsigned char *b,unsigned at,unsigned value){memcpy(b+at,&value,4);}
static void real(unsigned char *b,unsigned at,float value){memcpy(b+at,&value,4);}
static void synthetic(unsigned char bank[640],unsigned char grips[172])
{
    memset(bank,0,640);memcpy(bank,"PTH1",4);word(bank,4,1);word(bank,8,1);word(bank,12,1);
    word(bank,16,32);word(bank,20,80);word(bank,24,96);word(bank,28,544);
    word(bank,32+20,1);word(bank,32+44,0x100001d0);
    word(bank,80+4,0x10000010);word(bank,80+8,1);word(bank,80+12,10);
    unsigned char *b=bank+96;word(b,16,0x10000020);word(b,20,10);word(b,24,0x20003);
    word(b,32,0x10000030);word(b,36,0x10000050);word(b,40,2);word(b,44,2);
    word(b,48+16,9);real(b,48+16+4,9);word(b,80+16,9);
    word(b,112,6);word(b,116,0x100000b4);for(int k=0;k<3;k++)real(b,112+36+k*4,1);
    word(b,180,0x100000c0);word(b,184,0x100000f0);word(b,188,0x10004);
    const float verts[12]={-2,0,-2,2,0,-2,-2,0,2,2,0,2};memcpy(b+192,verts,sizeof verts);
    word(b,264,0x100001e0);word(b,268,18);word(b,272,0x10001);
    unsigned short indices[20];for(unsigned i=0;i<20;i++)indices[i]=i&3;
    memcpy(b+480,indices,sizeof indices);
    word(b,288,4);word(b,292,0x10000164);for(int k=0;k<3;k++)real(b,288+36+k*4,1);
    for(int v=0;v<8;v++)for(int k=0;k<3;k++)real(b,356+v*12+k*4,(v&(1<<k))?2:-2);
    word(b,464,0x10000070);word(b,468,0x10000120);
    memset(grips,0,172);memcpy(grips,"GRP1",4);word(grips,4,1);word(grips,8,1);word(grips,12,1);
    for(int k=0;k<3;k++)real(grips,16+(36+k)*4,k+1);
}
static void compare(const PathWorld *a,const PathWorld *b,const Events *ea,const Events *eb)
{
    assert(a->clock==b->clock && a->count==b->count && a->error==b->error);
    assert(!memcmp(a->order,b->order,a->count*sizeof(unsigned)));
    assert(!memcmp(ea,eb,sizeof *ea));
    for(unsigned i=0;i<64;i++) {
        const PathInstance *x=a->slots+i,*y=b->slots+i;
        PathInstance cx=*x,cy=*y;cx.vertices=cy.vertices=NULL;
        cx.geometry[0]=cx.geometry[1]=cy.geometry[0]=cy.geometry[1]=NULL;
        if(memcmp(&cx,&cy,sizeof cx)) {
            const unsigned char *px=(const void *)&cx,*py=(const void *)&cy;
            for(unsigned k=0;k<sizeof cx;k++)if(px[k]!=py[k]){fprintf(stderr,"slot %u offset %u: %u != %u tick %u\n",i,k,px[k],py[k],a->clock);break;}
            abort();
        }
        if(x->nvertices)assert(!memcmp(x->vertices,y->vertices,x->nvertices*12));
        for(int k=0;k<2;k++)if(x->ntri)assert(!memcmp(x->geometry[k],y->geometry[k],x->ntri*sizeof(ColTri)));
        if(x->surface) {
            const ColTri *xc,*xp,*yc,*yp;
            assert(col_contact(a->collision,x->surface,&xc,&xp)==2 && col_contact(b->collision,y->surface,&yc,&yp)==2);
            assert(!memcmp(xc,yc,x->ntri*sizeof(ColTri)) && !memcmp(xp,yp,x->ntri*sizeof(ColTri)));
        }
    }
}
static void exercise(const void *bank,size_t length,const void *grips,size_t grip_length,int synthetic_bank)
{
    PathWorld *a=calloc(1,sizeof *a),*b=calloc(1,sizeof *b);assert(a && b);
    Collision ca={0},cb={0};Events ea={0},eb={0};
    assert(!pathworld_bind(a,bank,length,&ca) && !pathworld_bind(b,bank,length,&cb));
    assert(!pathworld_bind_grips(a,grips,grip_length) && !pathworld_bind_grips(b,grips,grip_length));
    a->defer_bodies=b->defer_bodies=1;a->context=&ea;b->context=&eb;
    a->sound_input=b->sound_input=input;a->sound_output=b->sound_output=output;a->released=b->released=released;
    for(unsigned path=0;path<a->npaths;path++) {
        unsigned count=synthetic_bank || !path ? 64:a->ntypes;
        for(unsigned n=0;n<count;n++) {
            unsigned args[7]={n%6,n%a->ntypes,path,n==1 ? 10000:n*37,137,0,0};
            unsigned x=pathworld_spawn(a,n+1,args),y=pathworld_spawn(b,n+1,args);assert(x==y);
            if(x) {a->slots[x&63].task.special=b->slots[y&63].task.special=1;
                if(n%3==0)a->slots[x&63].task.sound=b->slots[y&63].task.sound=17;}
        }
        if(!a->count)continue;
        for(unsigned frame=0;frame<80;frame++) {
            ea.count=eb.count=0;memset(ea.events,0,sizeof ea.events);memset(eb.events,0,sizeof eb.events);ea.tick=eb.tick=frame;
            float player[3]={0,0,20},camera[3]={0,0,0};
            if(frame && a->count)memcpy(player,a->slots[a->order[0]].task.pos,12);
            player[2]+=20;if(frame%13==12)player[0]+=1000;
            memcpy(camera,player,12);if(frame&1)camera[0]+=1000;
            if(frame%11==0)for(unsigned i=0;i<a->count;i++) {
                unsigned h=a->slots[a->order[i]].task.handle;pathworld_control(a,h,0xb);pathworld_control(b,h,0xb);
            }
            /* Progress from the preceding tick during player physics/draws.
               Frame 5 deliberately misses its deadline without a worker step. */
            if(fake_state==1) {
                unsigned old_ticket=ticket,old_invalidated=invalidated,old_prepared=prepared;
                traffic_me_service(); /* rendering must never join pending traffic */
                assert(ticket==old_ticket && !ready && fake_state==1);
                assert(invalidated==old_invalidated && prepared==old_prepared && !delay_calls);
            }
            if(frame!=5)while(fake_state==1)advance();
            if(fake_state==2 && frame%2==0) {
                /* NPC completion precedes this render-side retirement. Free
                   the transport slot but preserve the ready result, including
                   its prefetch identity, until the exact next gameplay tick. */
                unsigned old_ahead=ahead,old_prepared=prepared;
                traffic_me_service();
                assert(!ticket && ready && owner==b && !fake_state && ahead==old_ahead);
                unsigned old_invalidated=invalidated;
                traffic_me_service();
                assert(ready && invalidated==old_invalidated && prepared==old_prepared && !delay_calls);
                compare(a,b,&ea,&eb); /* no early world/collision/audio commit */
            }
            if(frame==8) {
                online=0;
                if(a->count){unsigned i=a->order[0];a->slots[i].task.rate=b->slots[i].task.rate=3.f;}
            }
            TrafficMeTick t=traffic_me_begin(b,player,camera);
            if(frame!=5 && frame!=6)while(fake_state==1)advance();
            compare(a,b,&ea,&eb);
            if(t.submitted && frame==6)reset=1;
            if(frame==7 && a->count) {unsigned i=a->order[0];a->slots[i].task.rate=b->slots[i].task.rate=2.f;}
            int x=pathworld_tick(a,player,camera),y=traffic_me_finish(&t);assert(x==y);
            online=1;traffic_me_discard(&t);compare(a,b,&ea,&eb);checked_ticks++;
            assert(!delay_calls); /* no blocking waits, even on misses */
            if(x)break;
            /* Share exact box terms only inside this immutable limb sample.
               Exercise lazy materialization against the uncached world. */
            if(a->count && frame%3==0) {
                PathBodyQuery query;pathworld_body_query_begin(&query);
                const PathInstance *first=a->slots+a->order[0];
                for(unsigned bone=0;bone<20;bone++) {
                    float sphere[4]={first->body_coarse[0]+bone*.125f,first->body_coarse[1],first->body_coarse[2],3.f};
                    float previous[3]={sphere[0]-.25f,sphere[1],sphere[2]-.5f};
                    PathBodyHit ha[64],hb[64];memset(ha,0,sizeof ha);memset(hb,0,sizeof hb);
                    int na=pathworld_candidate_contacts(a,NULL,0,sphere,sphere,previous,bone,1,0x7ef,ha,64);
                    int nb=pathworld_candidate_contacts_prepared(b,NULL,0,sphere,sphere,previous,bone,1,0x7ef,hb,64,&query);
                    assert(na==nb && !memcmp(ha,hb,sizeof ha));
                }
            }
            /* Exact lazy actor boxes and towing history must also agree. */
            for(unsigned i=0;i<a->count;i++) {
                unsigned h=a->slots[a->order[i]].task.handle;
                if(a->slots[a->order[i]].body_valid && frame%3==0)assert(pathworld_body_prepare(a,h)==pathworld_body_prepare(b,h));
            }
            compare(a,b,&ea,&eb);
        }
        ea.count=eb.count=0;memset(ea.events,0,sizeof ea.events);memset(eb.events,0,sizeof eb.events);
        pathworld_reset(a);pathworld_reset(b);compare(a,b,&ea,&eb);
    }
    if(synthetic_bank)assert(ea.created && ea.deleted);
    gameplay=0;traffic_me_forget(b);gameplay=1;
    /* Teardown/error cleanup must retire even a partly evaluated request. */
    unsigned args[7]={0,0,0,0,100,0,0};pathworld_spawn(b,999,args);
    float p[3]={0};TrafficMeTick t=traffic_me_begin(b,p,p);
    if(t.submitted){advance();gameplay=0;refuse_once=1;traffic_me_discard(&t);
        assert(!ticket && !owner && !fake_state && delay_calls);delay_calls=0;gameplay=1;}
    pathworld_reset(b);free(ca.surfaces);free(cb.surfaces);free(a);free(b);
}
int main(int argc,char **argv)
{
    for(unsigned i=0;i<32768;i++)fsca[i]=(float)sin(i*(6.2831853071795864769/65536.));
    if(argc>1) {
        char name[2048];snprintf(name,sizeof name,"%s/source_data_player_fsca.jsd",argv[1]);
        size_t length;unsigned char *data=read_file(name,&length);assert(length==131120);memcpy(fsca,data+48,sizeof fsca);free(data);
    }
    unsigned char bank[640],grips[172];synthetic(bank,grips);exercise(bank,sizeof bank,grips,sizeof grips,1);
    if(argc>1)for(int stage=1;stage<=6;stage++)if(stage!=4) {
        char name[2048];size_t nb,ng;snprintf(name,sizeof name,"%s/traffic%d.bin",argv[1],stage);void *b=read_file(name,&nb);
        snprintf(name,sizeof name,"%s/traffic%d_grips.bin",argv[1],stage);void *g=read_file(name,&ng);
        exercise(b,nb,g,ng,0);free(b);free(g);printf("stage %d equivalence passed\n",stage);
    }
    assert(prepared && invalidated && !delay_calls);
    assert(used_me>100 && ahead_hits>100 && used_cpu && late_jobs && stale_jobs && detail_misses);
    assert(prepared_surfaces && spilled_surfaces && prepared_grips && checked_ticks>=80);
    assert(last_prepared<sizeof job && sizeof job+256<=TRAFFIC_ME_WORK_BYTES);
    printf("ME used=%u CPU deadline/reset/state fallbacks=%u ahead=%u late=%u stale=%u detail misses=%u gameplay sleeps=0\n",used_me,used_cpu,ahead_hits,late_jobs,stale_jobs,detail_misses);
    printf("traffic motion/collision/towing/audio/reset/ownership checks passed; workspace=%zu ticks=%u surfaces=%u spills=%u grips=%u\n",
        sizeof job,checked_ticks,prepared_surfaces,spilled_surfaces,prepared_grips);return 0;
}
