/* Deterministic host transport around the real mixer worker. The hook runs
 * after computation and before reply publication, while input banks remain
 * borrowed. This tests lifetime/commit behavior, not ME hardware or timing. */
ReverbStorage audio_reverb_storage;
static AudioMixJob transport_job;
static AudioMixJob *mix_job=&transport_job;
static Smsb transport_sequences[2][AUDIO_JOB_SEQUENCES];
static unsigned transport_jobs,transport_bank;
static int transport_reply,transport_active;
void audio_me_init(void)
{
    memset(mix_job,0,sizeof *mix_job);transport_bank=transport_jobs=0;transport_active=1;
    packed_reverb_reset(&audio_reverb_storage.bank[0]);
    packed_reverb_reset(&audio_reverb_storage.bank[1]);
    mix_job->storage=&audio_reverb_storage;
    mix_job->input.sequences=transport_sequences[0];mix_job->output.sequences=transport_sequences[1];
    mix_job->sequence_capacity=AUDIO_JOB_SEQUENCES;
}
AudioMixJob *audio_me_mix_buffer(void){return mix_job;}
int audio_me_reserve_mix(unsigned count){assert(count<=AUDIO_JOB_SEQUENCES);return 1;}
int audio_me_full_mixer(void){return transport_active;}
void audio_me_retry_mix(unsigned frames){(void)frames;}
int audio_me_owns_state(void){return transport_active;}
int audio_me_quarantined(void){return 0;}
void audio_me_service_resume(void){}
void audio_me_release_idle_mix(void){}
void audio_me_collect(AudioMeProfile *out){memset(out,0,sizeof *out);}
int audio_me_mix(unsigned count,int reset)
{
    assert(transport_active && count<=REVERB_JOB_FRAMES);
    mix_job->count=count;mix_job->reset=reset;mix_job->bank=transport_bank;
    mix_job->serial=++transport_jobs;
    transport_reply=audio_mix_job_execute(mix_job);
    assert(transport_reply==(int)(0x4d49584au^mix_job->serial^count));
    AUDIO_ME_TEST_HOOK();
    transport_bank^=1;return transport_reply;
}
AudioReverbBuffer *audio_me_reverb_buffer(void){assert(0);return NULL;}
int audio_me_process(const int *sends,int (*wet)[2],unsigned count,int reset)
{(void)sends;(void)wet;(void)count;(void)reset;assert(0);return -1;}
int audio_me_force_cpu(void)
{packed_reverb_recover(&audio_reverb_storage,transport_bank);transport_active=0;return 1;}
int audio_me_shutdown(void){transport_active=0;return 1;}
void me_note_suspend(void){}
void me_note_resume(void){}
void me_note_exit(void){}
