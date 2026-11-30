#ifndef JGR_GRAFFITI_LIBRARY_H
#define JGR_GRAFFITI_LIBRARY_H

enum {
    GRAFFITI_BUILTINS = 34, GRAFFITI_EDITOR_ID = 34, GRAFFITI_FIRST_PICTURE = 35,
    GRAFFITI_LAST_ID = 254, GRAFFITI_DESIGN = 1, GRAFFITI_PICTURE = 2, GRAFFITI_ERASE_MAX = 15,
    GRAFFITI_ART_TOO_LARGE = -2
};
typedef struct GraffitiEntry {
    unsigned char id,kind,erase;
    char name[64];
} GraffitiEntry;

/* Sizes 0/1/2 are Small, Large and X-Large. All in-memory pixels are GE
   ABGR4444 and use the dimensions from graffiti_texture_size.h. */
int graffiti_art_list(unsigned size,GraffitiEntry *entries,int capacity);
/* Gameplay and cutscenes only read game assets or prepared save data. */
unsigned short *graffiti_art_load(unsigned size,unsigned id); /* aligned, caller frees */
int graffiti_art_save(unsigned size,const char *name,const unsigned short *pixels);
int graffiti_art_has_design(unsigned size);
/* Garage actions that can open the original JPEG for a newly selected picture. */
int graffiti_art_import_picture(unsigned size,unsigned id);
int graffiti_art_set_erase(unsigned size,unsigned id,unsigned erase);
int graffiti_art_available(unsigned size,unsigned id,char missing[64]);
#endif
