#include <pspmoduleexport.h>
#define NULL ((void *) 0)

extern int module_start;
extern int module_stop;
extern int module_info;
static const unsigned int __syslib_exports[6] __attribute__((section(".rodata.sceResident"))) = {
	0xD632ACDB,
	0xCEE8593C,
	0xF01D73A7,
	(unsigned int) &module_start,
	(unsigned int) &module_stop,
	(unsigned int) &module_info,
};

extern int jgr_geometry_counter;
static const unsigned int __JgrGeometryCounters_exports[2] __attribute__((section(".rodata.sceResident"))) = {
	0xDD41B91A,
	(unsigned int) &jgr_geometry_counter,
};

const struct _PspLibraryEntry __library_exports[2] __attribute__((section(".lib.ent"), used)) = {
	{ NULL, 0x0000, 0x8000, 4, 1, 2, (unsigned int *) &__syslib_exports },
	{ "JgrGeometryCounters", 0x0000, 0x4001, 4, 0, 1, (unsigned int *) &__JgrGeometryCounters_exports },
};
