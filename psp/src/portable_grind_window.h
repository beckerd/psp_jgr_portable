#ifndef PORTABLE_GRIND_WINDOW_H
#define PORTABLE_GRIND_WINDOW_H

/* Source sheet 25 is a 128-pixel mullion grid. Two prepared views let the
 * GE sample the original per-strip wrap modes within the same draw. */
enum { GRIND_GRID = 25, GRIND_GRID_WIDTH = 128,
       GRIND_GRID_REPEAT_START = 1, GRIND_GRID_CLAMP_START = 260 };

#endif
