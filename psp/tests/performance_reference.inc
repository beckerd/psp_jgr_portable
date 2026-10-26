/* Frozen pre-audit arithmetic and loop order, 2026-10-26. Independent
   equivalence oracles; not compiled into the game. */
#ifdef TEST_REFERENCE_POSE
static inline void reference_sample(const CharSampleCursor *cursor,unsigned bone,CharPose *pose)
{
    const JgcBone *b=cursor->bones+bone;
    memcpy(pose->pos,b->pos,sizeof pose->pos);
    memcpy(pose->ang,b->ang,sizeof pose->ang);
    memcpy(pose->scl,b->scl,sizeof pose->scl); pose->ev=b->ev;pose->keyed=0;
    if (!cursor->channels) return;
    const JgcChan *cn=cursor->channels+bone;
    const unsigned char *keys=cursor->keys;
    int k=cursor->k,k1=cursor->k1;float t=cursor->t;
    if (cn->npos) {
        pose->keyed|=1;
        const float *a=(const float *)(keys+cn->off_pos)+(k<(int)cn->npos ? k : cn->npos-1)*3;
        const float *d=(const float *)(keys+cn->off_pos)+(k1<(int)cn->npos ? k1 : cn->npos-1)*3;
        for (int i=0;i<3;i++) pose->pos[i]=a[i]+(d[i]-a[i])*t;
        pose->ev&=~1u;
    }
    if (cn->nang) {
        pose->keyed|=2;
        const short *a=(const short *)(keys+cn->off_ang)+(k<(int)cn->nang ? k : cn->nang-1)*3;
        const short *d=(const short *)(keys+cn->off_ang)+(k1<(int)cn->nang ? k1 : cn->nang-1)*3;
        for (int i=0;i<3;i++) pose->ang[i]=a[i]+(int)((short)(d[i]-a[i])*t);
        pose->ev&=~2u;
    }
    if (cn->nscl) {
        pose->keyed|=4;
        const float *a=(const float *)(keys+cn->off_scl)+(k<(int)cn->nscl ? k : cn->nscl-1)*3;
        const float *d=(const float *)(keys+cn->off_scl)+(k1<(int)cn->nscl ? k1 : cn->nscl-1)*3;
        for (int i=0;i<3;i++) pose->scl[i]=a[i]+(d[i]-a[i])*t;
        pose->ev&=~4u;
    }
}


#endif
#ifdef TEST_REFERENCE_AUDIO
static void reference_mix_osb(AudioJobOsb *m,float dry[][2],int *sends,unsigned n,int enabled)
{
    for(unsigned i=0;i<n && m->voice.active;i++) {
        unsigned tl=(m->total>>8)+smsb_envelope_tick(&m->envelope),gain[2];
        source_aica_gains(m->level,(tl>255?255:tl)<<8,gain);
        int sample=osb_next(&m->voice);
        dry[i][0]+=((sample*(int)gain[0])>>15)*(1.f/32768.f);
        dry[i][1]+=((sample*(int)gain[1])>>15)*(1.f/32768.f);
        if(enabled && !(m->voice.program.dsp&15))sends[i]+=source_aica_dsp(sample,tl,m->voice.program.dsp>>4);
        if(m->envelope.state==4)m->voice.active=0;
    }
}

#endif
#ifdef TEST_REFERENCE_SKIN
static int reference_skin(PedMeJob *j)
{
    PedMeEntry *e=j->entry+j->next;const PedNativePlan *p=(const void *)e->plan;
    const unsigned char *blob=e->plan;
    if(j->phase==3) {
        const PedNativePoint *positions=(const void *)(blob+p->positions);
        const PedNativeRun *runs=(const void *)(blob+p->runs);
        for(unsigned work=0;work<64 && j->run<p->nruns;work++) {
            const PedNativeRun *r=runs+j->run;unsigned i=r->first+j->point;
            const float *m=j->mats[r->owner],*v=&positions[i].x;PedNativePoint *w=j->world+i;
            w->x=m[0]*v[0]+m[1]*v[1]+m[2]*v[2]+m[3];w->y=m[4]*v[0]+m[5]*v[1]+m[6]*v[2]+m[7];
            w->z=m[8]*v[0]+m[9]*v[1]+m[10]*v[2]+m[11];w->w=0;
            if(++j->point==r->count){j->run++;j->point=0;}
        }
        if(j->run==p->nruns)j->phase=4;
        return 0;
    }
    return -1;
}
#endif
