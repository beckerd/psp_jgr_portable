#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/npc.h"
#include "../src/npc_audio.h"
#include "../src/npc_visibility.h"
static NpcAudioType NPC_AUDIO_TYPES[76];static NpcAudioRoute NPC_AUDIO_ROUTES[25];
#include "../src/npc_pedestrian.inc"
static int transport,abort_after,voice_failure,events[MAX_PED+13][4];static Ped *event_people;
static struct {int (*step)(void *);void *job;int done;} pending[2];
static unsigned pending_count,dispatches,joins,chains;static int chain_busy;
static struct SoundState {float x,y,z,depth;int seen,visible,near;} heard[MAX_PED+13][4];
static void sound(void *ctx,Ped *p,int action)
{(void)ctx;int count=++events[p-event_people][action];
 heard[p-event_people][action]=(struct SoundState){p->x,p->y,p->z,p->audio_depth,p->seen,p->visible,p->near};
 if((!voice_failure || (voice_failure==2 && count>=2)) && (action==NPC_SOUND_AMBIENT || action==NPC_SOUND_REACTION))p->sound=1;}
int pedestrian_me_begin(int (*step)(void *),void *job,size_t bytes)
{
    PedestrianJob *j=job;assert(!pending_count);dispatches++;
    assert(bytes==((offsetof(PedestrianJob,result)+j->count*sizeof j->result[0]+63u)&~(size_t)63u));
    assert(bytes<=sizeof *j && !((uintptr_t)j&63u));
    if(j->count==62)assert(bytes<sizeof *j/4);
    if(!transport)return 0;
    pending[0].step=step;pending[0].job=job;pending[0].done=0;pending_count=1;return 1;
}
int pedestrian_me_chain(int (*step)(void *),void *job,size_t bytes)
{
    assert(pending_count==1 && bytes==sizeof(PedestrianViewJob));
    assert(!((uintptr_t)job&63u) && job!=pending[0].job);chains++;
    if(chain_busy)return 0;
    pending[1].step=step;pending[1].job=job;pending[1].done=0;pending_count=2;return 1;
}
static int worker_step(void)
{
    for(unsigned i=0;i<pending_count;i++)if(!pending[i].done) {
        pending[i].done=pending[i].step(pending[i].job);return 0;
    }
    return 1;
}
int pedestrian_me_finish(void)
{
    PedestrianJob *j=pending[0].job;assert(pending_count);joins++;
    unsigned size=(j->result[j->count-1].index+1)*sizeof(Ped);
    Ped *original=malloc(size);memcpy(original,j->people,size);
    int done=0,n=0;
    do {done=worker_step();n++;}while(!done && (transport==1 || n<abort_after));
    assert(!memcmp(original,j->people,size));free(original);
    pending_count=0;
    return transport==1 && done;
}
int pedestrian_me_poll(void)
{
    for(unsigned i=0;i<pending_count;i++)if(!pending[i].done)return -1;
    return pending_count ? pedestrian_me_finish():0;
}
void pedestrian_me_cancel(void){} /* acknowledgement deliberately deferred to finish */
static void legacy_ambient(Npcs *s,Ped *p,unsigned ticks)
{
    if(!s->sound_event || (unsigned)p->type>=76 || (unsigned)p->route>=25)return;
    for(unsigned t=0;t<ticks;t++)if(source_npc_ambient(&p->ambient_clock,p->type,p->knocked>0?6:p->nwp==1?3:2,
        p->audio_depth,!!p->sound,NPC_AUDIO_TYPES+p->type,NPC_AUDIO_ROUTES+p->route,&p->ambient_reference))sound(NULL,p,NPC_SOUND_AMBIENT);
}
static void legacy(Npcs *s,unsigned tick,float dt,float px,float pz,float speed,unsigned ticks)
{
    for(int i=0;i<s->count;i++) {
        Ped *p=s->p+i;if(!p->active || p->list>=1000)continue;
        if(!p->seen){if(!p->visible)p->seen=1;continue;}
        float ddx=p->x-px,ddz=p->z-pz;
        if(p->knocked>0){p->knocked-=dt*30.f;p->frame+=dt*30.f;if(p->knocked<=0)p->knocked=0;continue;}
        if(p->visible && speed>0 && ddx*ddx+ddz*ddz<144.f) {
            float dx=px-p->x,dz=pz-p->z;int side=dx*cosf(p->yaw)-dz*sinf(p->yaw)<0;
            p->knock_motion=(p->type==43 || p->type==44)?1:p->type==45?27+side:p->type==46?29+side:24+side;
            p->knocked=120;p->frame=0;sound(NULL,p,NPC_SOUND_REACTION);continue;
        }
        if(p->nwp<2){p->frame+=dt*30.f;legacy_ambient(s,p,ticks);continue;}
        if(!p->visible)continue;
        int next=p->cur+p->dir;if(next>=p->nwp || next<0){p->dir=-p->dir;next=p->cur+p->dir;}
        float dx=p->wp[next][0]-p->x,dz=p->wp[next][2]-p->z,d=sqrtf(dx*dx+dz*dz),step=p->speed*30.f*dt;
        if(d<=step){p->x=p->wp[next][0];p->z=p->wp[next][2];p->cur=next;}
        else {p->x+=dx/d*step;p->z+=dz/d*step;p->yaw=atan2f(dx,dz);}
        p->frame+=dt*30.f;legacy_ambient(s,p,ticks);
    }
}
static float sine(int a){return sinf(a*(6.283185307f/65536.f));}
static void legacy_view(Npcs *s,const float view[16],const NpcVisibility *v)
{
    for(int i=0;i<s->count;i++) {
        Ped *p=s->p+i;if(!p->active || p->list>=1000)continue;
        float y=p->y+8.5f;
        float cx=view[0]*p->x+view[1]*y+view[2]*p->z+view[3],cy=view[4]*p->x+view[5]*y+view[6]*p->z+view[7];
        p->audio_depth=-(view[8]*p->x+view[9]*y+view[10]*p->z+view[11]);
        p->visible=npc_visibility_class(v,cx,cy,p->audio_depth);
        p->opacity=npc_visibility_opacity(v,p->visible,p->audio_depth);p->near=p->seen && p->visible && p->opacity>0.f;
    }
}
int main(void)
{
    static Ped initial[MAX_PED+13],expected[MAX_PED+13],actual[MAX_PED+13];
    Npcs s={.p=actual,.count=MAX_PED+13,.sound_event=sound},reference=s;reference.p=expected;
    for(unsigned i=0;i<76;i++)NPC_AUDIO_TYPES[i]=(NpcAudioType){.reference=1,.period=3};
    for(unsigned i=0;i<25;i++)NPC_AUDIO_ROUTES[i]=(NpcAudioRoute){.reference=2,.period=4};
    for(unsigned i=0;i<MAX_PED+13;i++) {
        Ped *p=initial+i;p->active=i%11!=0;p->seen=i%7!=0;p->visible=i%5!=0;p->type=i%76;p->route=i%25;
        p->list=i%9==0?1000:0;p->x=(int)(i%13)-6;p->z=(int)(i%17)-8;p->yaw=i*.23f;p->y=5.f;
        p->frame=i*.7f;p->knocked=i%8==0?1.f:0.f;p->speed=.25f;p->dir=1;p->audio_depth=50;
        p->ambient_clock=605;p->nwp=i%3?2:1;p->wp[1][0]=20;p->wp[1][2]=30;
    }
    for(transport=0;transport<3;transport++)for(abort_after=1;abort_after<80;abort_after+=7) {
        memcpy(expected,initial,sizeof initial);memcpy(actual,initial,sizeof initial);
        event_people=expected;memset(events,0,sizeof events);legacy(&reference,7,1.f/30.f,1,2,1,2);
        int wanted[ MAX_PED+13 ][4];memcpy(wanted,events,sizeof wanted);
        event_people=actual;memset(events,0,sizeof events);pedestrian_job=(PedestrianJob){.dt=1.f/30.f,.px=1,.pz=2,.speed=1,.audio_ticks=2,.tick=7,.sound_enabled=1};
        pedestrian_run(&s);assert(!memcmp(expected,actual,sizeof actual));assert(!memcmp(wanted,events,sizeof events));
        pedestrian_job.mode=1;pedestrian_job.visibility=npc_visibility_params(0x3555,sine);
        npc_visibility_aspect(&pedestrian_job.visibility,480.f/272.f);
        float view[16]={1,0,0,0,0,1,0,0,0,0,-1,-80,0,0,0,1};memcpy(pedestrian_job.view,view,64);
        for(unsigned i=0;i<MAX_PED+13;i++) {
            Ped *p=expected+i;if(!p->active || p->list>=1000)continue;
            p->audio_depth=p->z+80;p->visible=npc_visibility_class(&pedestrian_job.visibility,p->x,p->y+8.5f,p->audio_depth);
            p->opacity=npc_visibility_opacity(&pedestrian_job.visibility,p->visible,p->audio_depth);p->near=p->seen && p->visible && p->opacity>0;
        }
        pedestrian_run(&s);assert(!memcmp(expected,actual,sizeof actual));
    }
    for(voice_failure=0;voice_failure<3;voice_failure++)for(transport=0;transport<3;transport++) {
        memset(initial,0,sizeof initial);
        for(unsigned i=0;i<2;i++)initial[i]=(Ped){.active=1,.seen=1,.type=i?44:1,.nwp=1,.audio_depth=50,.ambient_clock=605};
        memcpy(expected,initial,sizeof initial);memcpy(actual,initial,sizeof initial);
        event_people=expected;memset(events,0,sizeof events);legacy(&reference,7,1.f/30.f,1,2,0,1205);
        int wanted[MAX_PED+13][4];memcpy(wanted,events,sizeof wanted);
        event_people=actual;memset(events,0,sizeof events);pedestrian_job=(PedestrianJob){.dt=1.f/30.f,.audio_ticks=1205,.sound_enabled=1};
        pedestrian_run(&s);assert(!memcmp(expected,actual,sizeof actual));assert(!memcmp(wanted,events,sizeof events));
    }
    voice_failure=0;transport=1;
    for(unsigned active=0;active<=MAX_PED+13;active+=active==0?62:271) {
        memset(actual,0,sizeof actual);
        for(unsigned i=0;i<active;i++)actual[i]=(Ped){.active=1,.seen=1,.type=1,.nwp=1,.frame=2};
        dispatches=0;pedestrian_job=(PedestrianJob){.dt=1.f/30.f};
        pedestrian_start(&s);
        for(unsigned i=0;i<active;i++)assert(actual[i].frame==2); /* no early commit */
        pedestrian_finish();assert(dispatches==(active+MAX_PED-1)/MAX_PED);
        for(unsigned i=0;i<active;i++)assert(actual[i].frame==3);
    }
    ColTri floor={.v={-256,0,-256,0,0,256,256,0,-256},.mask=65535};
    int starts[2]={0,1},index=0;
    Collision world={.tri=&floor,.ntri=1,.x0=-256,.z0=-256,.cell=512,.gw=1,.gh=1,.cellstart=starts,.cellidx=&index};
    for(transport=0;transport<3;transport++)for(unsigned tick=0;tick<8;tick++) {
        for(unsigned i=0;i<MAX_PED+13;i++) {
            actual[i]=(Ped){.active=i%3!=0,.seen=1,.visible=1,.nwp=2,.dir=1,.y=5};
            actual[i].wp[1][0]=actual[i].wp[1][2]=1;
        }
        pedestrian_job=(PedestrianJob){.collision=&world,.dt=1.f/30.f,.tick=tick};pedestrian_run(&s);
        for(unsigned i=0;i<MAX_PED+13;i++) {
            float wanted=actual[i].active && !((i+tick)&7)?0.f:5.f;
            assert(fabsf(actual[i].y-wanted)<.0001f); /* original index, never compacted slot */
        }
    }
    /* Chaining must consume movement/ground/seen results without committing
       live actors or invoking sound on begin. Cover idle/partial/completed
       predecessors, multi-batch crowds, successor admission failure and
       cancellation in either job. Sound retains the previous view fields. */
    float view[16]={1,0,0,0,0,1,0,0,0,0,-1,-80,0,0,0,1};
    NpcVisibility visibility=npc_visibility_params(0x3555,sine);npc_visibility_aspect(&visibility,480.f/272.f);
    for(unsigned active=0;active<=MAX_PED+13;active+=active==0?62:271)
    for(transport=0;transport<3;transport++)for(chain_busy=0;chain_busy<2;chain_busy++)
    for(unsigned eager=0;eager<3;eager++)for(abort_after=1;abort_after<100;abort_after+=7) {
        memset(initial,0,sizeof initial);
        for(unsigned i=0;i<active;i++) {
            initial[i]=(Ped){.active=1,.seen=i%7!=0,.visible=i%5!=0,.near=1,.nwp=2,.dir=1,.speed=1,
                .x=(int)(i%13)-6,.y=5,.z=(int)(i%17)-8,.frame=3,.type=i%2?44:1,.audio_depth=50,.ambient_clock=605};
            initial[i].wp[1][0]=20;initial[i].wp[1][2]=30;
        }
        memcpy(expected,initial,sizeof initial);memcpy(actual,initial,sizeof initial);
        voice_failure=eager;event_people=expected;memset(events,0,sizeof events);memset(heard,0,sizeof heard);
        Npcs quiet_reference=reference;quiet_reference.sound_event=NULL;
        legacy(&quiet_reference,7,1.f/30.f,1,2,0,2);
        for(unsigned i=0;i<active;i++)if(initial[i].seen && initial[i].visible && !((i+7)&7))expected[i].y=0;
        int wanted[MAX_PED+13][4];memcpy(wanted,events,sizeof wanted);
        legacy_view(&reference,view,&visibility);
        event_people=actual;memset(events,0,sizeof events);memset(heard,0,sizeof heard);
        pedestrian_job=(PedestrianJob){.collision=&world,.dt=1.f/30.f,.tick=7};
        unsigned before=joins;pedestrian_start(&s);
        if(transport && eager)for(unsigned n=0;n<(eager==1?3u:1000u);n++)if(worker_step())break;
        pedestrian_begin_view(&s,view,visibility);
        assert(joins==before && !memcmp(actual,initial,sizeof actual));
        if(transport && eager==2)while(!worker_step()){} /* both can finish before CPU collection */
        pedestrian_finish();assert(!pending_count);
        assert(!memcmp(expected,actual,sizeof actual));assert(!memcmp(wanted,events,sizeof events));
    }
    for(transport=0;transport<3;transport++)for(voice_failure=0;voice_failure<3;voice_failure++) {
        chain_busy=0;abort_after=2;memset(initial,0,sizeof initial);
        for(unsigned i=0;i<2;i++)initial[i]=(Ped){.active=1,.seen=1,.visible=1,.near=1,.nwp=1,.type=i?44:1,.audio_depth=50,.ambient_clock=605};
        memcpy(expected,initial,sizeof initial);memcpy(actual,initial,sizeof initial);
        event_people=expected;memset(events,0,sizeof events);memset(heard,0,sizeof heard);legacy(&reference,7,1.f/30.f,1,2,0,1205);
        int wanted[MAX_PED+13][4];memcpy(wanted,events,sizeof wanted);
        struct SoundState wanted_heard[MAX_PED+13][4];memcpy(wanted_heard,heard,sizeof heard);legacy_view(&reference,view,&visibility);
        event_people=actual;memset(events,0,sizeof events);memset(heard,0,sizeof heard);
        pedestrian_job=(PedestrianJob){.dt=1.f/30.f,.audio_ticks=1205,.sound_enabled=1};
        pedestrian_start(&s);pedestrian_begin_view(&s,view,visibility);pedestrian_finish();
        assert(!memcmp(expected,actual,sizeof actual));assert(!memcmp(wanted,events,sizeof events));assert(!memcmp(wanted_heard,heard,sizeof heard));
    }
    assert(chains);
    puts("pedestrian state/cancellation checks passed");return 0;
}
