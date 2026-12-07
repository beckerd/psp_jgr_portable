#include <assert.h>
#define PSP_SEEK_CUR 1
#include "../src/npc.c"
NpcAudioType NPC_AUDIO_TYPES[76];NpcAudioRoute NPC_AUDIO_ROUTES[25];
static unsigned proxies,cones,dispatches;static int cancelled;
static int view_testing;static int (*view_step)(void *);static void *view_job;
static int (*chain_step)(void *);static void *chain_job;static unsigned view_joins;
/* Set when the test runs a crowd job to its end: poll then reports it done. */
static int view_done,chain_done;
int pedestrian_me_begin(int (*step)(void *),void *job,size_t bytes)
{(void)bytes;if(view_job)return 0;view_step=step;view_job=job;view_done=0;
 if(step==pedestrian_occlusion_step){dispatches++;if(cancelled){step(job);return 1;}while(!step(job)){} }
 else assert(view_testing);return 1;}
int pedestrian_me_chain(int (*step)(void *),void *job,size_t bytes)
{(void)bytes;assert(view_job && !chain_job);chain_step=step;chain_job=job;chain_done=0;return 1;}
int pedestrian_me_finish(void){assert(view_job);view_joins++;while(!view_step(view_job)){}view_job=NULL;
 if(chain_job){while(!chain_step(chain_job)){}chain_job=NULL;}return 1;}
int pedestrian_me_poll(void)
{
    if(view_job && view_step==pedestrian_occlusion_step && !cancelled){view_job=NULL;return 1;}
    if(view_job && view_done && (!chain_job || chain_done)){view_job=chain_job=NULL;return 1;}
    return view_job ? -1:0;
}
void pedestrian_me_cancel(void){}
void chars_pose_join(void){}
float player_fsca_sin(int angle){return sinf(angle*(6.283185307f/65536.f));}
int pedestrian_me_execute(int (*step)(void *),void *job,size_t bytes)
{
    (void)bytes;dispatches++;
    if(cancelled){step(job);return 0;}
    while(!step(job)){}return 1;
}
void chars_ped_occlusion_profile(unsigned out[2]){out[0]=out[1]=0;}
unsigned stage_ped_proxy_count(const Stage *s){(void)s;return proxies;}
unsigned stage_actor_occluders(const Stage *s){(void)s;return cones;}
int stage_ped_proxy_occluded(const Stage *s,const float point[3],unsigned *tested)
{(void)s;*tested=1;return ((int)point[0]&1)==0;}
int stage_actor_occluded(const Stage *s,const float center[3],const float extent[3])
{(void)s;(void)extent;return ((int)center[0]&1)==0;}
int chars_actor_visible(const Chars *c,int model,const float root[16])
{(void)c;(void)model;(void)root;return 1;}
int chars_actor_bounds(const Chars *c,int model,const float root[16],float center[3],float extent[3])
{(void)c;(void)model;center[0]=root[3];center[1]=root[7];center[2]=root[11];extent[0]=extent[1]=extent[2]=1;return 1;}
int col_render_occlusion(const Collision *c,const float eye[3],const float target[3],ColRenderOcclusionStats *stats)
{(void)c;(void)eye;stats->triangle_tests=1;return ((int)target[0]&1)==0?COL_RENDER_BLOCKED:COL_RENDER_CLEAR;}
int main(void)
{
    Ped people[MAX_PED+13]={0};Npcs s={.p=people,.count=MAX_PED+13};Chars bank={.base=(void *)"present"};
    for(unsigned i=0;i<MAX_PED+13;i++)people[i]=(Ped){.active=i%7!=0,.near=i%5!=0,.list=i%11?0:1000,.pmodel=0,.x=i};
    for(int mode=0;mode<4;mode++)for(unsigned blockers=0;blockers<2;blockers++)for(cancelled=0;cancelled<2;cancelled++) {
        npcs_occlusion_mode(mode);proxies=cones=blockers;dispatches=0;
        NpcOcclusionProfile discarded;npcs_occlusion_profile(&discarded);
        npcs_prepare_occlusion(&s,&bank,NULL,NULL,(float[3]){0});
        unsigned candidates=0,hidden=0;int needed=mode==NPC_OCCLUSION_AGGRESSIVE || (mode && blockers);
        for(unsigned i=0;i<MAX_PED+13;i++) {
            int eligible=people[i].active && people[i].near && people[i].list<1000;
            candidates+=eligible;
            if(i<MAX_PED){int blocked=eligible && needed && !(i&1);hidden+=blocked;assert(pedestrian_hidden(&s,&bank,i)==blocked);}
        }
        NpcOcclusionProfile p;npcs_occlusion_profile(&p);
        assert(dispatches==(unsigned)needed && p.candidates==candidates && p.hidden==hidden && p.kept==candidates-hidden);
    }
    view_testing=1;proxies=cones=0;npcs_occlusion_mode(NPC_OCCLUSION_PROXIES);
    for(unsigned i=0;i<MAX_PED+13;i++)people[i]=(Ped){.active=i<62,.seen=1,.visible=1,.near=1,.pmodel=0,.z=10};
    float view[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    npcs_view_begin(&s,view,0x3555,480.f/272.f);
    assert(view_job && people[0].near); /* old fields retained while independent CPU work runs */
    npcs_prepare_occlusion(&s,&bank,NULL,NULL,(float[3]){0});
    /* The ME is late: the draw is never given a CPU copy. It keeps the old
       fields and the batch stays in flight until the update collects it. */
    assert(view_job && people[0].near && people[0].visible);
    unsigned waited=view_joins;npcs_update_finish();
    assert(!view_job && view_joins==waited+1 && !people[0].near && !people[0].visible);
    /* Production update entry points retain street inputs across independent
       work, but commit before the next tick and before a street-list edit. */
    s.count=62;
    for(unsigned i=0;i<62;i++)people[i]=(Ped){.active=1,.seen=1,.visible=1,.nwp=1};
    npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
    assert(view_job && people[0].frame==0);
    npcs_set_list(&s,1001,1);assert(view_job && people[0].frame==0);
    npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
    assert(view_job && people[0].frame==1);
    npcs_set_list(&s,0,0);assert(!view_job && people[0].frame==2 && !people[0].active);
    npcs_set_list(&s,0,1);people[0].seen=1;
    npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
    assert(view_job && people[0].frame==0);npcs_update_finish();
    assert(!view_job && people[0].frame==1);
    npcs_update(&s,NULL,1.f/30.f,0,0,0,0);
    assert(!view_job && people[0].frame==2); /* old API stays synchronous */
    for(unsigned i=0;i<62;i++)people[i]=(Ped){.active=1,.seen=1,.visible=1,.near=1,.nwp=2,.dir=1,.speed=1,.z=3};
    for(unsigned i=0;i<62;i++)people[i].wp[1][2]=-20;
    unsigned before=view_joins;
    npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
    npcs_view_begin(&s,view,0x3555,480.f/272.f);
    assert(view_job && chain_job && view_joins==before && people[0].z==3 && people[0].frame==0);
    /* Display wait / city preparation do not consume NPC fields. Even when
       both worker jobs complete during that interval, commit stays deferred. */
    while(!view_step(view_job)){}view_done=1;while(!chain_step(chain_job)){}chain_done=1;
    assert(people[0].z==3 && people[0].frame==0);
    npcs_prepare_occlusion(&s,&bank,NULL,NULL,(float[3]){0});
    assert(!view_job && !chain_job && people[0].z==2 && people[0].frame==1 && people[0].audio_depth==-2);
    npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);npcs_view_begin(&s,view,0x3555,480.f/272.f);
    npcs_set_list(&s,0,0);assert(!view_job && !chain_job && !people[0].active);
    npcs_set_list(&s,0,1);people[0].seen=1;
    npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);npcs_view_begin(&s,view,0x3555,480.f/272.f);
    float second[16];memcpy(second,view,sizeof second);second[11]=-100;
    npcs_view_begin(&s,second,0x3555,480.f/272.f); /* repeated view drains old ownership */
    assert(view_job && !chain_job);npcs_view_finish();
    assert(view_job && people[0].audio_depth!=100-people[0].z); /* still on the ME */
    npcs_update_finish();assert(!view_job && people[0].audio_depth==100-people[0].z);
    /* Production bracketing includes appended encounter records and keeps
       their controllers current. A street outside the mask stays on CPU. */
    s.count=MAX_PED+13;
    for(unsigned ticks=2;ticks<=4;ticks++) {
        for(unsigned i=0;i<MAX_PED+13;i++)people[i]=(Ped){.list=2000};
        for(unsigned i=0;i<62;i++)people[i]=(Ped){.active=1,.seen=1,.visible=1,.near=1,.nwp=2,.dir=1,.speed=1,.z=3};
        for(unsigned i=0;i<62;i++)people[i].wp[1][2]=-20;
        people[MAX_PED]=(Ped){.active=1,.list=2000,.atk_timer=10};
        people[MAX_PED+12]=(Ped){.active=1,.seen=1,.visible=1,.nwp=1};
        before=view_joins;npcs_ticks_begin(&s,ticks);assert(pedestrian_ticks.owner==&s);
        for(unsigned tick=0;tick<ticks;tick++) {
            npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
            assert(!view_job && view_joins==before && people[0].frame==0);
            assert(people[MAX_PED].frame==tick+1 && people[MAX_PED+12].frame==tick);
        }
        npcs_ticks_end();assert(view_job && !chain_job && pedestrian_job.nticks==ticks && pedestrian_job.count==62);
        npcs_view_begin(&s,second,0x3555,480.f/272.f);
        assert(chain_job && view_joins==before && people[0].z==3);
        /* Two ticks: the ME finished during the draw. More: it is late, so the
           draw keeps the old tick and the next update collects the same result. */
        if(ticks==2){while(!view_step(view_job)){}view_done=1;while(!chain_step(chain_job)){}chain_done=1;}
        npcs_view_finish();assert(!pedestrian_tail_owner);
        if(ticks!=2) {
            assert(view_job && chain_job && people[0].frame==0 && people[0].z==3);
            assert(people[MAX_PED+12].frame==ticks); /* the CPU tail commits at once */
            npcs_update_finish();
        }
        assert(!view_job && !chain_job);
        assert(people[0].frame==ticks && people[0].z==3.f-ticks && people[0].audio_depth==97.f+ticks);
        assert(people[MAX_PED].frame==ticks && people[MAX_PED+12].frame==ticks);
        /* Street list edits drain the collector before mutating live inputs. */
        before=view_joins;npcs_ticks_begin(&s,2);
        npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
        assert(!view_job);npcs_set_list(&s,0,0);
        assert(!pedestrian_ticks.owner && !pedestrian_owner && !pedestrian_tail_owner && view_joins==before);
        assert(people[0].frame==ticks+1 && !people[0].active);
    }
    /* Synthetic oversized street populations use the existing bounded jobs. */
    for(unsigned i=0;i<MAX_PED+13;i++)people[i]=(Ped){.active=1,.seen=1,.nwp=1};
    npcs_ticks_begin(&s,2);assert(!pedestrian_ticks.owner);
    for(unsigned tick=0;tick<2;tick++)npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
    npcs_ticks_end();npcs_update_finish();
    for(unsigned i=0;i<MAX_PED+13;i++)assert(people[i].frame==2);
    /* Movement finishing after the occlusion pass must not change the
       position used for this frame's early poses or final draws. */
    s.count=1;proxies=1;
    people[0]=(Ped){.active=1,.visible=1,.near=1,.seen=1,.nwp=2,.dir=1,.speed=1,.z=-20};
    people[0].wp[1][0]=10;people[0].wp[1][2]=-20;
    npcs_update_begin(&s,NULL,1.f/30.f,0,0,0,0);
    npcs_view_begin(&s,view,0x3555,480.f/272.f);
    npcs_prepare_occlusion(&s,&bank,NULL,NULL,(float[3]){0});
    assert(people[0].x==0 && pedestrian_hidden(&s,&bank,0));
    while(!view_step(view_job)){}view_done=1;
    while(!chain_step(chain_job)){}chain_done=1;
    npcs_view_finish();
    assert(people[0].x==0 && pedestrian_hidden(&s,&bank,0));
    npcs_update_finish();
    assert(people[0].x==1 && !view_job && !chain_job);
    puts("pedestrian empty/compacted occlusion checks passed");return 0;
}
