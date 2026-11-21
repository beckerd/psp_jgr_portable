#ifndef JGR_RUNTIME_OPTIMIZATIONS_H
#define JGR_RUNTIME_OPTIMIZATIONS_H
/* Game Makefile defaults, independent of diagnostic instrumentation. Keep
   the validated native-resolution configuration in ordinary builds instead
   of relying on a private build command's JGR_EXTRA_CFLAGS. Explicit -D
   overrides remain available for reference tests. The temporary converter
   and standalone host fixtures do not opt into this gameplay configuration. */
#if !JGR_DEVICE_SETUP
/* Use the twelve-piece caster assembled from the installed PLAY and SPX1 banks. */
#ifndef JGR_SHADOW_SOURCE_PROXY
#define JGR_SHADOW_SOURCE_PROXY 0
#endif
#ifndef JGR_SHADOW_TWELVE_PIECES
#define JGR_SHADOW_TWELVE_PIECES 1
#endif
#ifndef JGR_CITY_MESH_REDUCE
#define JGR_CITY_MESH_REDUCE 1
#endif
#ifndef JGR_CITY_PLAN
#define JGR_CITY_PLAN 1
#endif
#ifndef JGR_CITY_PARTIAL
#define JGR_CITY_PARTIAL 1
#endif
#ifndef JGR_CITY_MATERIAL_ORDER
#define JGR_CITY_MATERIAL_ORDER 1
#endif
#ifndef JGR_CITY_PALETTE_TRIM
#define JGR_CITY_PALETTE_TRIM 1
#endif
#ifndef JGR_STATIC_PROPS
#define JGR_STATIC_PROPS 1
#endif
#ifndef JGR_PROP_BOUNDS
#define JGR_PROP_BOUNDS 1
#endif
#ifndef JGR_VEHICLE_NEAR
#define JGR_VEHICLE_NEAR 1
#endif
#ifndef JGR_ARROW_EARLY
#define JGR_ARROW_EARLY 1
#endif
#ifndef JGR_ARROW_CENTER
#define JGR_ARROW_CENTER 1
#endif
#ifndef JGR_CITY_PREP_REUSE
#define JGR_CITY_PREP_REUSE 1
#endif
#ifndef JGR_CITY_REPLAY
#define JGR_CITY_REPLAY 1
#endif
/* These experimental alternatives were not part of the accepted build. */
#ifndef JGR_CITY_CHAIN
#define JGR_CITY_CHAIN 0
#endif
#ifndef JGR_MATERIAL_CLASSIFY
#define JGR_MATERIAL_CLASSIFY 0
#endif
#ifndef JGR_WORLD_RESOLUTION
#define JGR_WORLD_RESOLUTION 4
#endif
#endif
#endif
