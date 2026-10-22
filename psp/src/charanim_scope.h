#ifndef JGR_CHARANIM_SCOPE_H
#define JGR_CHARANIM_SCOPE_H
#include "charanim.h"
/* Render helpers added for the Shibuya frame-rate work (2026-10). Kept out
   of charanim.h so the native replay source identity stays unchanged. */
/* One GU state setup for a run of draws from one bank (the pedestrian loop). */
void chars_actor_scope_begin(const Chars *bank);
void chars_actor_scope_end(void);
/* The node matrices of the most recent posed draw: serial advances once per
   draw that passed culling; the matrix copy fails for bones it did not pose. */
unsigned chars_posed_serial(void);
int chars_posed_matrix(unsigned bone,float out[16]);
#endif
