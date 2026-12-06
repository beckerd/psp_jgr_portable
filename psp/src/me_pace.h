#ifndef JGR_ME_PACE_H
#define JGR_ME_PACE_H
/* Waiting for a job on the second processor whose length is roughly known:
   the sound mix of one output block takes about as long as the mix of the
   block before it. me_wait looks every 200 us, and every look is a thread
   switch taken from the game: with a level's echo program running, a mix
   of 8.6 ms was 31 looks a block and cost the game 2 to 3 ms a frame (PSP,
   Shibuya GG at the roadblock). So the waiting thread first sleeps through
   most of the time the job before took, in one go, and only then looks.
   The job, and so the sound, is the same.
     ahead: the sleep. 300 us short of the expectation and 12 ms at most, so
            a wrong expectation costs less than a block of sound; none for a
            job expected to be over within three looks.
     next:  what the next job is expected to take: the time this wait took.
            A job found finished right after the sleep did not say how long
            it took, and the expectation comes down a quarter. */
#define ME_PACE_LEAST_US 600u
#define ME_PACE_MARGIN_US 300u
#define ME_PACE_MOST_US 12000u
static inline unsigned me_pace_ahead(unsigned expected_us)
{
    if(expected_us<=ME_PACE_LEAST_US)return 0;
    unsigned ahead=expected_us-ME_PACE_MARGIN_US;
    return ahead>ME_PACE_MOST_US ? ME_PACE_MOST_US:ahead;
}
static inline unsigned me_pace_next(unsigned expected_us,unsigned ahead_us,int looked,unsigned waited_us)
{return ahead_us && !looked ? expected_us-expected_us/4u:waited_us;}
/* me.c: the wait of me_wait with that sleep first. It leaves what the next
   job should take in *expected_us. Declared here, not in me.h, which the
   installer's identity covers and which this does not concern. */
int me_wait_paced(unsigned timeout_us,unsigned *expected_us);
#endif
