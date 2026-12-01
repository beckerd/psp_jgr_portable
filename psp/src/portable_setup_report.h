#ifndef JGR_PORTABLE_SETUP_REPORT_H
#define JGR_PORTABLE_SETUP_REPORT_H
#include <stdio.h>
#include "portable_install.h"
/* Append the outcome of one installer run to the setup log, in every build:
 * what the card refused, the state of scratch storage, and where the time
 * went by phase, recipe operation and kind of file call. Some sixty-five
 * lines, about 10 KiB, per run; nothing is written while setup is working. */
void jgr_setup_report(FILE *log,int status,const JgrInstallResult *result,unsigned elapsed_seconds);
#endif
