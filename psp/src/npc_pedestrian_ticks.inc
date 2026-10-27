/* Collect consecutive fixed ticks before dispatching independent street
   movement. Audio ownership can feed back into the next tick, so those
   people retain the ordered CPU path. No intermediate ME ticket is needed. */
static int pedestrian_tick_independent(const Npcs *s,const Ped *p,float px,float pz,float speed,float travel)
{
    if(!p->active || p->list>=1000)return 0;
    if(!s->sound_event)return 1;
    if(p->sound)return 0;
    /* Person 44's stationary cue clock advances even outside audio range. */
    if(p->type==44 && p->nwp==1)return 0;
    /* The previous-view depth is fixed throughout the simulation loop. */
    if((unsigned)p->type<76 && (unsigned)p->route<25 && p->audio_depth>0.f && p->audio_depth<100.f)return 0;
    if(speed>0.f && p->visible) {
        /* Bound all movement since the last commit, including waypoint
           reversals. A potentially audible reaction stays on the CPU. */
        float dx=p->x-px,dz=p->z-pz,radius=13.f+fabsf(p->speed)*travel;
        if(!(dx*dx+dz*dz>radius*radius))return 0;
    }
    return 1;
}
static void pedestrian_ticks_begin(Npcs *s,unsigned steps)
{
    if(steps>1 && s && s->count>0) {
        /* Encounter/wave tails share the array but not street movement.
           Only the dependent street results must fit the CPU tail job. */
        if(s->count>MAX_PED) {
            unsigned streets=0;
            for(int i=0;i<s->count;i++)if(s->p[i].active && s->p[i].list<1000 && ++streets>MAX_PED)return;
        }
        memset(&pedestrian_ticks,0,sizeof pedestrian_ticks);pedestrian_ticks.owner=s;
    }
}
static void pedestrian_tick_collect(Npcs *s,const Collision *collision,float dt,float px,float pz,float speed,unsigned tick)
{
    if(!pedestrian_ticks.owner)return;
    float travel=pedestrian_ticks.travel+dt*30.f;
    int flush=s!=pedestrian_ticks.owner || pedestrian_ticks.count==PED_TICK_BATCH_MAX ||
        (pedestrian_ticks.count && pedestrian_ticks.collision!=collision);
    for(int i=0;!flush && i<s->count;i++)if(pedestrian_tick_selected((unsigned)i) &&
        !pedestrian_tick_independent(s,s->p+i,px,pz,speed,travel))flush=1;
    if(flush) {
        /* Inputs changed or capacity filled before dispatch. Replay the
           collected ticks now; never discard ticks or wait for a new job. */
        pedestrian_tick_totals[4]++;pedestrian_ticks_end(0);pedestrian_finish();
        pedestrian_ticks_begin(s,2);travel=dt*30.f;
    }
    if(!pedestrian_ticks.owner)return;
    if(!isfinite(dt) || dt<0 || !isfinite(px) || !isfinite(pz) || !isfinite(speed)) {
        pedestrian_ticks_end(0);pedestrian_finish();return;
    }
    if(!pedestrian_ticks.count) {
        pedestrian_ticks.collision=collision;
        for(int i=0;i<s->count && i<MAX_PED;i++)if(pedestrian_tick_independent(s,s->p+i,px,pz,speed,travel))
            pedestrian_ticks.mask[i>>3]|=(unsigned char)(1u<<(i&7));
    }
    pedestrian_ticks.travel=travel;
    pedestrian_ticks.ticks[pedestrian_ticks.count++]=(PedestrianTick){dt,px,pz,speed,tick};
}
static void pedestrian_ticks_end(int submit)
{
    Npcs *s=pedestrian_ticks.owner;if(!s)return;
    if(!pedestrian_ticks.count){pedestrian_ticks.owner=NULL;return;}
    /* Preserve the last dependent tick until the ordinary consumer commits
       its sounds. Its CPU-private result can receive the current view while
       the independent movement/view chain remains owned by the ME. */
    if(pedestrian_owner) {
        unsigned bytes=(offsetof(PedestrianJob,result)+pedestrian_replay_job.count*sizeof(PedestrianResult)+63u)&~63u;
        memcpy(&pedestrian_tail,&pedestrian_replay_job,bytes);
        while(!pedestrian_step(&pedestrian_tail)){}
        pedestrian_tail_owner=pedestrian_owner;pedestrian_owner=NULL;
    }
    PedestrianJob *j=&pedestrian_job;memset(j,0,offsetof(PedestrianJob,result));
    j->people=s->p;j->collision=pedestrian_ticks.collision;j->nticks=pedestrian_ticks.count;
    memcpy(j->ticks,pedestrian_ticks.ticks,j->nticks*sizeof j->ticks[0]);
    for(int i=0;i<s->count;i++)if(pedestrian_tick_selected((unsigned)i))j->result[j->count++].index=i;
    pedestrian_ticks.owner=NULL;pedestrian_ticks.count=0;
    pedestrian_async=pedestrian_view_requested=pedestrian_view_async=0;
    pedestrian_scan=(unsigned)s->count; /* the complete bounded population */
    if(!j->count)return;
    pedestrian_tick_totals[0]++;pedestrian_tick_totals[1]+=j->nticks;
    pedestrian_tick_totals[2]+=j->count*j->nticks;
    pedestrian_batch_counts[0]++;pedestrian_batch_counts[1]+=j->count;
    size_t bytes=(offsetof(PedestrianJob,result)+j->count*sizeof j->result[0]+63u)&~(size_t)63u;
    memcpy(&pedestrian_replay_job,j,bytes);pedestrian_owner=s;
    pedestrian_async=submit && pedestrian_me_begin(pedestrian_step,j,bytes);
}
void npcs_me_tick_profile(unsigned out[5])
{memcpy(out,pedestrian_tick_totals,sizeof pedestrian_tick_totals);}
