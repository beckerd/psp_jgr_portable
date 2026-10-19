/* Host-only declarations for unrelated HUD data pulled in by player.h.
 * These pose/route tests never use HUD tables. The production declarations
 * assert the PSP's 32-bit pointer ABI, which cannot hold on a 64-bit host.
 * Leave storage undefined so an accidental dependency fails at link time. */
#ifndef JGR_TEST_HOST_HUD_TABLES_H
#define JGR_TEST_HOST_HUD_TABLES_H
#define JGR_SOURCE_DATA_PTR_HUD_TEXT_INC
#define JGR_SOURCE_DATA_PTR_TRICK_HUD_TABLES_INC
extern const char *HUD_NOTICE_TEXT[2], *TRICK_NAMES[7][30];
extern char HUD_DIGITS[11][3], TRICK_SUFFIX[16];
extern int TRICK_POINTS[20], TRICK_BONUS[16];
extern unsigned char TRICK_GRIND_IDS[16][2][6], TRICK_AIR_IDS[16][2][4];
#endif
