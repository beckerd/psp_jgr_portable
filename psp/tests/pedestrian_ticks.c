/* Use the independent single-tick oracle and fault-injected transport. */
#define main pedestrian_state_reference_main
#include "pedestrian_state.c"
#undef main
static void update_sounds(Npcs *s)
{for(int i=0;i<s->count;i++)if(s->p[i].sound)s->sound_event(s->sound_context,s->p+i,NPC_SOUND_UPDATE);}
static void collect_tick(Npcs *s,const Collision *world,unsigned tick,float px,float pz,float speed)
{
    pedestrian_finish();update_sounds(s);
    pedestrian_tick_collect(s,world,1.f/30.f,px,pz,speed,tick);
    pedestrian_job=(PedestrianJob){.collision=world,.dt=1.f/30.f,.px=px,.pz=pz,.speed=speed,
        .tick=tick,.audio_ticks=1,.sound_enabled=s->sound_event!=NULL};
    pedestrian_start(s);
}
static void reference_tick(Npcs *s,const Collision *world,unsigned tick,float px,float pz,float speed)
{
    /* Ground is tested at the same original-index stagger after movement. */
    int ground[MAX_PED]={0};
    for(int i=0;i<s->count;i++) {
        Ped *p=s->p+i;float dx=p->x-px,dz=p->z-pz;
        ground[i]=p->active && p->list<1000 && p->seen && !(p->knocked>0) &&
            !(p->visible && speed>0 && dx*dx+dz*dz<144.f) && p->nwp>=2 && p->visible && !((i+tick)&7);
    }
    update_sounds(s);legacy(s,tick,1.f/30.f,px,pz,speed,1);
    if(world)for(int i=0;i<s->count;i++)if(ground[i])s->p[i].y=0;
}
int main(void)
{
    Ped original[62],expected[62],actual[62];
    for(unsigned i=0;i<76;i++)NPC_AUDIO_TYPES[i]=(NpcAudioType){.reference=1,.period=3};
    for(unsigned i=0;i<25;i++)NPC_AUDIO_ROUTES[i]=(NpcAudioRoute){.reference=2,.period=4};
    ColTri floor={.v={-1024,0,-1024,0,0,1024,1024,0,-1024},.mask=65535};
    int starts[2]={0,1},index=0;
    Collision world={.tri=&floor,.ntri=1,.x0=-1024,.z0=-1024,.cell=2048,.gw=1,.gh=1,.cellstart=starts,.cellidx=&index};
    float view[16]={1,0,0,0,0,1,0,0,0,0,-1,-80,0,0,0,1};
    NpcVisibility visibility=npc_visibility_params(0x3555,sine);npc_visibility_aspect(&visibility,480.f/272.f);
    for(unsigned ticks=2;ticks<=4;ticks++)for(transport=0;transport<3;transport++)
    for(voice_failure=0;voice_failure<3;voice_failure++)for(unsigned eager=0;eager<2;eager++)
    for(chain_busy=0;chain_busy<2;chain_busy++)for(unsigned changed=0;changed<3;changed++) {
        memset(original,0,sizeof original);
        for(unsigned i=0;i<62;i++) {
            Ped *p=original+i;
            *p=(Ped){.active=i%17!=0,.seen=i%7!=0,.visible=i%5!=0,.near=1,.nwp=2,.dir=1,
                .speed=.7f,.x=100.f+i,.z=-100.f,.y=5,.type=i%3?1:44,.audio_depth=500,.ambient_clock=605,
                .knocked=i%11==0?1.f:0.f,.frame=1.25f,.list=i%13==0?1000:0};
            p->wp[0][0]=p->x;p->wp[0][2]=p->z;p->wp[1][0]=p->x+.4f;p->wp[1][2]=p->z+.4f;
            if(i%9==0)p->audio_depth=50; /* sound-sensitive CPU path */
            if(i%8==0)p->sound=1;
            if(i==1){p->x=1;p->z=2;} /* reaction-dependent CPU path */
            if(i==9 || i==18)p->nwp=1; /* special-person / ordinary ambient */
            if(i==27){p->nwp=1;p->audio_depth=500;} /* inaudible special clock still advances */
        }
        memcpy(expected,original,sizeof original);memcpy(actual,original,sizeof original);
        Npcs ref={.p=expected,.count=62,.sound_event=sound},s=ref;s.p=actual;
        event_people=expected;memset(events,0,sizeof events);memset(heard,0,sizeof heard);
        for(unsigned t=0;t<ticks;t++) {
            float px=changed==1 && t==1 ? 110.f:1.f;
            reference_tick(&ref,&world,7+t,px,2,t==0?0:1);
        }
        int wanted[MAX_PED+13][4];memcpy(wanted,events,sizeof wanted);
        struct SoundState wanted_heard[MAX_PED+13][4];memcpy(wanted_heard,heard,sizeof heard);
        legacy_view(&ref,view,&visibility);
        event_people=actual;memset(events,0,sizeof events);memset(heard,0,sizeof heard);
        unsigned before=joins;dispatches=0;abort_after=3;
        pedestrian_ticks_begin(&s,ticks);
        for(unsigned t=0;t<ticks;t++) {
            float px=changed==1 && t==1 ? 110.f:1.f;
            collect_tick(&s,&world,7+t,px,2,t==0?0:1);
            assert(!pending_count && joins==before && !dispatches); /* no between-tick handoff */
            if(changed==2 && t==0) { /* mutation barrier drains before list/collision editing */
                pedestrian_ticks_end(0);pedestrian_finish();pedestrian_ticks_begin(&s,ticks);
            }
        }
        pedestrian_ticks_end(1);assert(dispatches==1 && pedestrian_job.nticks>=1);
        if(transport && eager)while(!worker_step()){}
        pedestrian_begin_view(&s,view,visibility);
        if(transport && eager && !chain_busy)while(!worker_step()){}
        pedestrian_finish();assert(!pending_count && !pedestrian_tail_owner);
        assert(!memcmp(expected,actual,sizeof actual));
        assert(!memcmp(wanted,events,sizeof events));
        assert(!memcmp(wanted_heard,heard,sizeof heard));
    }
    /* More than the bounded descriptor count flushes without dropping ticks. */
    transport=1;voice_failure=chain_busy=0;
    memset(actual,0,sizeof actual);actual[0]=(Ped){.active=1,.seen=1,.nwp=1,.audio_depth=500};
    Npcs s={.p=actual,.count=1};pedestrian_ticks_begin(&s,9);event_people=actual;
    unsigned before=joins;dispatches=0;
    for(unsigned tick=0;tick<9;tick++)collect_tick(&s,NULL,tick,0,0,0);
    assert(!dispatches && joins==before);pedestrian_ticks_end(1);while(!worker_step()){}pedestrian_finish();
    assert(actual[0].frame==9 && dispatches==1 && !pedestrian_owner);
    puts("pedestrian consecutive tick checks passed: exact state/sounds/ground, no intermediate jobs or waits, replay and mutation barriers");
    return 0;
}
