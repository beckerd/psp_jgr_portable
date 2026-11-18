#ifndef JGR_PORTABLE_SHADOW_PROXY_BAKE_H
#define JGR_PORTABLE_SHADOW_PROXY_BAKE_H

#include <stdio.h>

/* Convert an aligned PSH1 bank from the supported disc to an SPX1 sidecar. */
int jgr_shadow_proxy_bake(const void *source,size_t size,FILE *output);

#endif
