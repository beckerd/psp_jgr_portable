#ifndef JGR_PORTABLE_GRIND_CONVERT_H
#define JGR_PORTABLE_GRIND_CONVERT_H
#include "portable_disc.h"
#include <stdio.h>
int jgr_grind_lights(JgrDisc *,const char *temporary_directory,FILE *);
int jgr_grind_signs(JgrDisc *,FILE *);
int jgr_grind_source_mips(JgrDisc *,const char *assets,FILE *);
int jgr_love_source_mips(JgrDisc *,const char *assets,FILE *);
#endif
