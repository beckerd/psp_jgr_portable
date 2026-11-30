#include "graffiti_gallery.h"
#include "graffiti_texture_size.h"
#include "audio.h"
#include "font.h"
#include "gfx.h"
#include <pspctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIZES = 3, COLUMNS = 10, VISIBLE_SLOTS = 60, MAX_EXTRAS = 255 - GRAFFITI_BUILTINS };
enum { UNLOCKED = 0x37a, EQUIPPED = 0x3e5 };
static const char smaller_photo[] = "TRY A SMALLER JPEG";
struct GraffitiCaptions {
    char names[SIZES * GRAFFITI_BUILTINS][24];
    char comments[SIZES * GRAFFITI_BUILTINS * 2][24];
};

unsigned graffiti_menu_directions(GraffitiNavigation *nav, unsigned pressed, unsigned held,
                                  int lx, int ly, float seconds, int repeat)
{
    static const unsigned keys[] = {PSP_CTRL_LEFT, PSP_CTRL_RIGHT, PSP_CTRL_UP, PSP_CTRL_DOWN};
    unsigned analog = 0;
    /* 04a6bc: an analog edge crosses half the stick's range. */
    if (lx <= 64) analog |= PSP_CTRL_LEFT;
    if (lx >= 192) analog |= PSP_CTRL_RIGHT;
    if (ly <= 64) analog |= PSP_CTRL_UP;
    if (ly >= 192) analog |= PSP_CTRL_DOWN;
    unsigned buttons = pressed | (analog & ~nav->analog);
    nav->analog = analog;
    /* 04ac56 and 04a620: the grid repeats the D-pad at 15 source ticks,
       then every three. The two-item menu and size selection use edges. */
    for (int i = 0; i < 4; i++) {
        if (!(held & keys[i])) { nav->held[i] = 0; continue; }
        nav->held[i] += seconds * 30.f;
        if (nav->held[i] >= 15.f) {
            if (repeat) buttons |= keys[i];
            do nav->held[i] -= 3.f; while (nav->held[i] >= 15.f);
        }
    }
    return buttons;
}

static void read_captions(const char *name, char (*lines)[24], int count)
{
    FILE *f = fopen(name, "r");
    if (!f) return;
    for (int i = 0; i < count && fgets(lines[i], sizeof *lines, f); i++)
        lines[i][strcspn(lines[i], "\r\n")] = 0;
    fclose(f);
}

static void enter_page(GraffitiGallery *g, int page, unsigned equipped)
{
    g->page = page;
    int count = g->extra ? graffiti_art_list(page, g->extra, MAX_EXTRAS) : -1;
    g->extra_count = count > 0 ? count : 0;
    g->error = count < 0 ? "COULD NOT READ CUSTOM GRAFFITI" : NULL;
    if (g->cursor[page] < 0) {
        int index = equipped < GRAFFITI_BUILTINS ? (int)equipped : 0;
        for (int i = 0; i < g->extra_count; i++)
            if (g->extra[i].id == equipped) { index = GRAFFITI_BUILTINS + i; break; }
        g->cursor[page] = index;
    }
    if (g->cursor[page] >= GRAFFITI_BUILTINS + g->extra_count)
        g->cursor[page] = 0;
}

static int load_preview(GraffitiGallery *g, int size, unsigned id)
{
    unsigned short *pixels = graffiti_art_load(size, id);
    if (!pixels) return 0;
    if (g->preview[size].px) {
        gfx_wait_idle();
        free(g->preview[size].px);
    }
    g->preview[size] = (Tex2d){pixels,graffiti_texture_width(size),graffiti_texture_height(size)};
    return 1;
}

void graffiti_gallery_open(GraffitiGallery *g, const unsigned char *save)
{
    memset(g, 0, sizeof *g);
    g->captions = calloc(1, sizeof *g->captions);
    if (g->captions) {
        read_captions("grf_names.txt", g->captions->names, SIZES * GRAFFITI_BUILTINS);
        read_captions("grf_desc.txt", g->captions->comments, 2 * SIZES * GRAFFITI_BUILTINS);
    }
    g->extra = malloc(MAX_EXTRAS * sizeof *g->extra);
    for (int i = 0; i < SIZES; i++) {
        g->cursor[i] = -1;
        if (!load_preview(g, i, save[EQUIPPED+i]) && save[EQUIPPED+i] != 0)
            load_preview(g, i, 0);
    }
    enter_page(g, 0, save[EQUIPPED]);
}

void graffiti_gallery_close(GraffitiGallery *g)
{
    gfx_wait_idle();
    for (int i = 0; i < SIZES; i++) free(g->preview[i].px);
    free(g->captions);
    free(g->extra);
    memset(g, 0, sizeof *g);
}

int graffiti_gallery_step(GraffitiGallery *g, unsigned buttons, unsigned char *save)
{
    int page = g->page;
    if (!g->grid) {
        int next = page;
        if ((buttons & PSP_CTRL_UP) && page > 0) next--;
        else if ((buttons & PSP_CTRL_DOWN) && page < SIZES-1) next++;
        if (next != page) {
            enter_page(g, next, save[EQUIPPED+next]);
            audio_menu_sound(0);
        }
        if (buttons & PSP_CTRL_CROSS) { g->grid = 1; audio_menu_sound(1); }
        else if (buttons & PSP_CTRL_CIRCLE) { audio_menu_sound(3); return 1; }
        else if (buttons & PSP_CTRL_START) { audio_menu_sound(3); return 2; }
        return 0;
    }

    int index = g->cursor[page], next = index, total = GRAFFITI_BUILTINS + g->extra_count;
    GraffitiEntry *extra = index >= GRAFFITI_BUILTINS ? &g->extra[index-GRAFFITI_BUILTINS] : NULL;
    unsigned id = extra ? extra->id : (unsigned)index;
    if (buttons & PSP_CTRL_LEFT) { if (index > 0) next--; }
    else if (buttons & PSP_CTRL_RIGHT) { if (index + 1 < total) next++; }
    else if (buttons & PSP_CTRL_UP) { if (index >= COLUMNS) next -= COLUMNS; }
    else if (buttons & PSP_CTRL_DOWN) { if (index + COLUMNS < total) next += COLUMNS; }
    else if (buttons & PSP_CTRL_CROSS) {
        if (extra || save[UNLOCKED + page*GRAFFITI_BUILTINS + index] == 1) {
            int ready = load_preview(g, page, id);
            int result = 0;
            if (!ready && extra && extra->kind == GRAFFITI_PICTURE) {
                result = graffiti_art_import_picture(page, id);
                if (result == 0) ready = load_preview(g, page, id);
            }
            if (ready) {
                save[EQUIPPED+page] = id;
                g->error = NULL;
                audio_menu_sound(extra ? 10 : 1);
            } else g->error = result == GRAFFITI_ART_TOO_LARGE ? smaller_photo : "THIS GRAFFITI COULD NOT BE LOADED";
        }
    } else if (buttons & PSP_CTRL_CIRCLE) { g->grid = 0; g->error = NULL; audio_menu_sound(3); }
    else if (buttons & PSP_CTRL_START) { audio_menu_sound(3); return 2; }
    else if (extra && extra->kind == GRAFFITI_PICTURE &&
             (buttons & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) {
        int erase = extra->erase + ((buttons & PSP_CTRL_RTRIGGER) ? 1 : -1);
        if (erase >= 0 && erase <= GRAFFITI_ERASE_MAX) {
            int result = graffiti_art_set_erase(page, id, erase);
            if (result == 0) {
                extra->erase = erase;
                g->error = NULL;
                if (save[EQUIPPED+page] == id && !load_preview(g, page, id))
                    g->error = "THIS GRAFFITI COULD NOT BE LOADED";
            } else g->error = result == GRAFFITI_ART_TOO_LARGE ? smaller_photo : "COULD NOT SAVE ERASE SETTING";
        }
    }
    if (next != index) { g->cursor[page] = next; g->error = NULL; audio_menu_sound(0); }
    return 0;
}

static void draw_caption(float y, const char *text)
{
    /* Original name and comment use 3/4 scale in the 640x480 canvas. */
    float sx = .75f;
    int width = font_real_source_width(text);
    if (width * sx > 306.f) sx = 306.f / width;
    font_real_draw_xy((464.f - .5f * width * sx) * .75f, y * (272.f/480.f),
                      sx * .75f, sx * (272.f/480.f), 0xff000000u, text);
}

static void draw_cursor(int cell)
{
    const float sx = .75f, sy = 272.f/480.f;
    float x = (336 + 26*(cell%COLUMNS))*sx, y = (124 + 26*(cell/COLUMNS))*sy;
    /* The original cursor has its own navy rectangle (09eec0). Keep the
       badge in the rectangle legible at the PSP's smaller resolution. */
    unsigned color = GCOLOR(0,0,110,255);
    gfx_quad(x-1,y-1,22*sx+2,2,color);
    gfx_quad(x-1,y+22*sy-1,22*sx+2,2,color);
    gfx_quad(x-1,y,2,22*sy,color);
    gfx_quad(x+22*sx-1,y,2,22*sy,color);
}

void graffiti_gallery_draw(const GraffitiGallery *g, const unsigned char *save,
                           const List2dSet *lists, const Tex2dSet *textures)
{
    int page = g->page, index = g->cursor[page];
    int first = index / VISIBLE_SLOTS * VISIBLE_SLOTS;
    list2d_draw(lists, 0x104/4, textures, 0, 0);
    list2d_draw(lists, 0x114/4, textures, 0, 0);
    list2d_draw(lists, 0x118/4, textures, 0, page*37.f);
    list2d_draw(lists, 0x130/4, textures, 0, 0);
    if (first == 0) list2d_draw(lists, (0x108 + 4*page)/4, textures, 0, 0);
    for (int i = first; i < GRAFFITI_BUILTINS + g->extra_count && i < first+VISIBLE_SLOTS; i++) {
        int badge;
        if (i < GRAFFITI_BUILTINS) {
            if (!save[UNLOCKED+page*GRAFFITI_BUILTINS+i]) continue;
            badge = 0x12c;
        } else badge = g->extra[i-GRAFFITI_BUILTINS].kind == GRAFFITI_DESIGN ? 0x128 : 0x124;
        int cell = i-first;
        list2d_draw(lists, badge/4, textures, 26*(cell%COLUMNS), 26*(cell/COLUMNS));
    }
    if (g->error) draw_caption(48, g->error);
    if (g->grid) {
        draw_cursor(index-first);
        if (!g->error && index >= GRAFFITI_BUILTINS) {
            const GraffitiEntry *entry = &g->extra[index-GRAFFITI_BUILTINS];
            draw_caption(48, entry->name);
            if (entry->kind == GRAFFITI_PICTURE) {
                char erase[32];
                snprintf(erase, sizeof erase, "L / R   ERASE %u", entry->erase);
                draw_caption(76, erase);
            }
        } else if (!g->error && g->captions) {
            int slot = page*GRAFFITI_BUILTINS + index;
            if (save[UNLOCKED+slot]) {
                draw_caption(48, g->captions->names[slot]);
                draw_caption(76, g->captions->comments[2*slot]);
                draw_caption(100, g->captions->comments[2*slot+1]);
            }
        }
    }
    /* 09f43c: three persistent equipped images. XL uses a half-width
       texture on PSP but its full 512x128 Dreamcast display rectangle. */
    for (int size = 0; size < SIZES; size++) {
        float y = 32.f + 144.f*size, width = 128<<size;
        gfx_quad(32.f*.75f, y*(272.f/480.f), width*.75f, 128.f*(272.f/480.f),
                 GCOLOR(120,120,120,255));
        if (g->preview[size].px)
            tex2d_draw_entry(&g->preview[size],32,y,width,128,0,0,0xffffffffu,0,0,1,1);
    }
}
