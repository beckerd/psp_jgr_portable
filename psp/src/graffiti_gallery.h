#ifndef JGR_GRAFFITI_GALLERY_H
#define JGR_GRAFFITI_GALLERY_H
#include "list2d.h"
#include "graffiti_library.h"

typedef struct {
    unsigned analog;
    float held[4];
} GraffitiNavigation;

typedef struct {
    int page, grid, cursor[3], extra_count;
    GraffitiEntry *extra;
    Tex2d preview[3];
    const char *error;
    struct GraffitiCaptions *captions;
} GraffitiGallery;

unsigned graffiti_menu_directions(GraffitiNavigation *nav, unsigned pressed, unsigned held,
                                  int lx, int ly, float seconds, int repeat);
void graffiti_gallery_open(GraffitiGallery *gallery, const unsigned char *save);
void graffiti_gallery_close(GraffitiGallery *gallery);
/* 0 stays in the gallery, 1 returns to its top menu, 2 to the garage. */
int graffiti_gallery_step(GraffitiGallery *gallery, unsigned buttons, unsigned char *save);
void graffiti_gallery_draw(const GraffitiGallery *gallery, const unsigned char *save,
                           const List2dSet *lists, const Tex2dSet *textures);
#endif
