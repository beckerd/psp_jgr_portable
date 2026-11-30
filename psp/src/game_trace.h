#ifndef JGR_GAME_TRACE_H
#define JGR_GAME_TRACE_H
#include "diagnostics.h"
#include <stdio.h>

/* Only diagnostic builds send gameplay traces to the development console.
   Required loading, audio and state changes belong outside these arguments. */
#if JGR_RUNTIME_REPORTS
#define JGR_GAME_TRACE(...) ((void)printf(__VA_ARGS__))
#else
#define JGR_GAME_TRACE(...) ((void)0)
#endif
#endif
