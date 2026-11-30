/* Called under scene_lock, returning under that lock. The worker never sees
   mutable game state. Main-thread controls only affect the next buffer. */
static void audio_commit_osb(AudioJobOsb *before,AudioJobOsb *after,
                             OsbVoice *v,SmsbEnvelope *e,unsigned index)
{
    if(!audio_job_voice_changed[index] && !memcmp(v,&before->voice,sizeof *v)) {
        *v=after->voice;
        if(!memcmp(e,&before->envelope,sizeof *e))*e=after->envelope;
    }
}
typedef struct {
    const unsigned char *sequence,*patch;
    int worker_slot;
    int volume[2],pan[2]; /* starting 8.8 values for controls issued during an idle job */
} AudioSequenceCapture;

static void audio_commit_sequences(const AudioSequenceCapture *banks,unsigned count,
                                   const AudioJobState *output,unsigned frames)
{
    for(unsigned i=0;i<count;i++) {
        Smsb *live=audio_job_sequence[i];
        const AudioSequenceCapture *before=banks+i;
        if(!live || audio_job_sequence_changed[i] ||
           live->sequence!=before->sequence || live->patch!=before->patch)continue;
        int worker_slot=before->worker_slot;
        if(worker_slot>=0)*live=output->sequences[worker_slot];
        else smsb_advance_idle_clock(live,frames);
        /* Multiple setters can arrive while the scene lock is released. As in
           a full snapshot, apply the last command from the original ramp. */
        for(unsigned slot=0;slot<2;slot++)for(unsigned pan=0;pan<2;pan++) {
            if(!audio_seq_controls[i][slot][pan].set)continue;
            int value=audio_seq_controls[i][slot][pan].value;
            int duration=audio_seq_controls[i][slot][pan].duration;
            if(pan) {
                if(worker_slot<0)live->pan_ramp[slot].current=before->pan[slot];
                smsb_fade_pan(live,slot,value,duration);
            } else {
                if(worker_slot<0)live->volume_ramp[slot].current=before->volume[slot];
                smsb_fade_volume(live,slot,value,duration);
            }
        }
    }
}
static int audio_finish_me(short *out,unsigned count,const AudioOsbMix *mix,unsigned voices)
{
    Smsb *seqs[AUDIO_JOB_SEQUENCES]={&final_sequence,&world_sequence,&menu_sequence,&enemy_sequence};
    AudioSequenceCapture banks[AUDIO_JOB_SEQUENCES];
    unsigned nseq=4,needed=0;
    if(event_audio)for(unsigned i=0;i<8;i++)seqs[nseq++]=event_audio->sequencers[i];
    for(unsigned i=0;i<nseq;i++)needed+=seqs[i]->sequence!=NULL;
    if(!audio_me_reserve_mix(needed))return 0;
    AudioMixJob *j=audio_me_mix_buffer();
    memcpy(audio_job_simple_epoch,audio_simple_epoch,sizeof audio_simple_epoch);
    AudioJobState *s=&j->input;
    Smsb *sequence_input=s->sequences;memset(s,0,sizeof *s);s->sequences=sequence_input;
    memset(audio_job_voice,0,sizeof audio_job_voice);
    memset(audio_job_voice_changed,0,sizeof audio_job_voice_changed);
    memset(audio_job_sequence,0,sizeof audio_job_sequence);
    memset(audio_job_sequence_changed,0,sizeof audio_job_sequence_changed);
    memset(audio_seq_controls,0,sizeof audio_seq_controls);
    s->enabled=reverb_enabled;s->mono=output_mono;s->paused=music_paused;
    s->music_gain=music_gain;s->speech_volume=speech_volume;
    s->osb_count=voices;
    for(unsigned i=0;i<voices;i++) {
        s->osb[i]=(AudioJobOsb){*mix[i].voice,*mix[i].envelope,mix[i].level,mix[i].total};
        audio_job_voice[i]=mix[i].voice;
    }
    s->garage=(AudioJobOsb){garage_voice,garage_envelope,garage_level,garage_total};
    audio_job_voice[AUDIO_JOB_OSB_MAX]=&garage_voice;
    /* Idle banks only need their clocks advanced after a successful reply.
       Their live voices, stream tables and control state stay on this CPU. */
    for(unsigned i=0;i<nseq;i++)if(seqs[i]->sequence) {
        Smsb *live=seqs[i];
        audio_job_sequence[i]=live;
        banks[i].sequence=live->sequence;banks[i].patch=live->patch;
        if(smsb_is_idle(live)) {
            banks[i].worker_slot=-1;
            for(unsigned slot=0;slot<2;slot++) {
                banks[i].volume[slot]=live->volume_ramp[slot].current;
                banks[i].pan[slot]=live->pan_ramp[slot].current;
            }
        } else {
            banks[i].worker_slot=(int)s->sequence_count;
            s->sequences[s->sequence_count++]=*live;
        }
    }
    s->movie=movie_voice;s->countdown=countdown_audio.playing;s->message=message_playing;
    if(message_playing_image)memcpy(s->message_chunks,message_playing_image->chunk,sizeof s->message_chunks);
    s->final_pcm=final_pcm;s->final_position=final_position;s->final_samples=final_samples;s->final_active=final_active;
    memcpy(s->final_gain,final_gain,sizeof s->final_gain);
    memcpy(s->sfx,voice,sizeof voice);memcpy(s->sfx_pcm,sfx_pcm,sizeof s->sfx_pcm);memcpy(s->sfx_len,sfx_len,sizeof s->sfx_len);
    unsigned music_count=audio_read_music(j->music,count);
    if(music_count<count)memset(j->music+music_count,0,(count-music_count)*sizeof *j->music);
    audio_decode_take(&j->music_decode);
    memcpy(j->music_decode_history,j->music_decode.history,sizeof j->music_decode_history);
    unsigned reset_serial=reverb_reset_request;
    int reset=reset_serial!=reverb_reset_seen;
    audio_memory_borrowed=audio_mix_pending=1;
    unsigned started=JGR_PROFILE_CLOCK();
    unlock_scene();
    int result=audio_me_mix(count,reset);
    unsigned done=JGR_PROFILE_CLOCK();
    lock_scene();
    if(result>=0) {
        audio_decode_retire(&j->music_decode);
        AudioJobState *a=&j->output;
        for(unsigned i=0;i<voices;i++)audio_commit_osb(s->osb+i,a->osb+i,mix[i].voice,mix[i].envelope,i);
        audio_commit_osb(&s->garage,&a->garage,&garage_voice,&garage_envelope,AUDIO_JOB_OSB_MAX);
        audio_commit_sequences(banks,nseq,a,count);
#define COMMIT_MOVIE(live,field,index) if(audio_job_simple_epoch[index]==audio_simple_epoch[index] && !memcmp(&(live),&s->field,sizeof(MovieVoice)))(live)=a->field
        COMMIT_MOVIE(movie_voice,movie,0);COMMIT_MOVIE(countdown_audio.playing,countdown,1);COMMIT_MOVIE(message_playing,message,2);
#undef COMMIT_MOVIE
        if(audio_job_simple_epoch[3]==audio_simple_epoch[3] && final_pcm==s->final_pcm && final_position==s->final_position && final_active==s->final_active){final_position=a->final_position;final_active=a->final_active;}
        for(unsigned i=0;i<NVOICE;i++)if(audio_job_simple_epoch[4+i]==audio_simple_epoch[4+i] && !memcmp(voice+i,s->sfx+i,sizeof *voice))memcpy(voice+i,a->sfx+i,sizeof *voice);
        memcpy(out,j->pcm,count*2*sizeof *out);reverb_reset_seen=reset_serial;
    } else memset(out,0,count*2*sizeof *out);
    /* A failed reset leaves the complete transaction and ALL old banks
       quarantined. Neither next callback nor a scene free can reuse them. */
    if(!audio_me_quarantined()){audio_mix_pending=0;audio_memory_release();}
    if(!audio_suspended && !audio_me_owns_state())audio_me_release_idle_mix();
#if defined(__PSP__) && JGR_RUNTIME_REPORTS
    if(mixer_detail_active)mixer_profile.worker_us+=done-started;
#else
    (void)started;(void)done;
#endif
    return 1;
}
