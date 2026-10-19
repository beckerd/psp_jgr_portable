/* Tests drive the production callback explicitly; no host audio device. */
#ifndef JGR_TEST_PSPAUDIOLIB_H
#define JGR_TEST_PSPAUDIOLIB_H
#include <assert.h>
static inline int pspAudioInit(void){return 0;}
static inline void pspAudioEnd(void){}
static inline void pspAudioSetVolume(int channel,int left,int right)
{assert(channel==0 && left==0x8000 && right==0x8000);}
static inline void pspAudioSetChannelCallback(int channel,void (*callback)(void *,unsigned,void *),void *user)
{assert(channel==0 && callback && !user);}
#endif
