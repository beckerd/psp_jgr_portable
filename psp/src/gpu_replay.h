#ifndef JGR_GPU_REPLAY_H
#define JGR_GPU_REPLAY_H
#include "diagnostics.h"
#include <stdio.h>
/* Fixed diagnostic storage is charged against the renderer arena. A temporary
   visible-colour copy (261120 bytes in 565 mode) is allocated only after the
   normal frame finishes, and freed before gameplay resumes. */
#define GPU_REPLAY_BYTES (96u*1024u)
#define GPU_REPLAY_POINTS 64u
#define GPU_REPLAY_DRAWS 1024u
#define GPU_REPLAY_ROUNDS 2u
#define GPU_REPLAY_SAMPLES 4u
#define GPU_REPLAY_LIVE 32u
enum { REPLAY_OK=0,REPLAY_OVERFLOW=1,REPLAY_CONTEXT=2,REPLAY_ALLOC=3,
       REPLAY_QUEUE=4,REPLAY_SYNC=5,REPLAY_IMAGE=6,REPLAY_CANCEL=7,REPLAY_COMMANDS=8 };
enum { REPLAY_MATERIAL_NONE,REPLAY_MATERIAL_STAGE,REPLAY_MATERIAL_TAG };
#if JGR_GPU_REPLAY
void gfx_replay_arm(void);
int gfx_replay_ready(void);
int gfx_replay_busy(void);
unsigned gfx_replay_result(void);
void gfx_replay_dump(FILE *out);
void gfx_replay_ack(void);
void gfx_replay_scope(unsigned section,unsigned group);
void gfx_replay_draw(unsigned kind,unsigned primitive,unsigned format,unsigned count,
                     const void *indices,const void *vertices);
void gfx_replay_material(unsigned kind,const void *bank,unsigned batch,unsigned texture,unsigned flags);
/* Poll only between complete replays. The main thread supplies its existing
   exit/suspend/physical-button policy without moving it into the GE backend. */
void gfx_replay_cancel_hook(int (*cancelled)(void));
#else
#define gfx_replay_scope(section,group) ((void)0)
#define gfx_replay_draw(kind,primitive,format,count,indices,vertices) ((void)0)
#define gfx_replay_material(kind,bank,batch,texture,flags) ((void)0)
#endif
#if JGR_GPU_REPLAY
static inline void gpu_replay_material_end(unsigned *scope)
{(void)scope;gfx_replay_material(0,NULL,0,0,0);}
#define GPU_REPLAY_MATERIAL(kind,bank,batch,texture,flags) \
    unsigned replay_material_scope __attribute__((cleanup(gpu_replay_material_end)))=0; \
    gfx_replay_material(kind,bank,batch,texture,flags)
#else
#define GPU_REPLAY_MATERIAL(kind,bank,batch,texture,flags) ((void)0)
#endif
#endif
