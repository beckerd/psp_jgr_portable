#include "graffiti_gallery.h"
#include <pspctrl.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int sounds, sound, loads, bad_id = -1, threshold, seen_textures, seen_badges, screen;
static unsigned drawn_size_mask;
static const unsigned short *expected[3];
static const int pictures = 38;
static int imports, import_error = -1, erase_error;

int audio_menu_sound(int program) { sounds++; sound=program; return 0; }
int graffiti_art_list(unsigned size, GraffitiEntry *out, int capacity)
{
    assert(size<3 && capacity>=pictures);
    for(int i=0;i<pictures;i++){
        out[i]=(GraffitiEntry){.id=GRAFFITI_EDITOR_ID+i, .kind=i?GRAFFITI_PICTURE:GRAFFITI_DESIGN};
        snprintf(out[i].name,sizeof out[i].name,"Design %d",i);
    }
    return pictures;
}
int graffiti_art_set_erase(unsigned size,unsigned id,unsigned erase)
{ assert(size==0 && id==GRAFFITI_FIRST_PICTURE);if(erase_error)return erase_error;threshold=erase;return 0; }
int graffiti_art_import_picture(unsigned size,unsigned id)
{ assert(size==0 && id==GRAFFITI_FIRST_PICTURE);imports++;return id==(unsigned)bad_id?import_error:0; }
unsigned short *graffiti_art_load(unsigned size,unsigned id)
{
    assert(size<3);loads++;
    if(id==(unsigned)bad_id)return NULL;
    unsigned short *pixel=malloc(sizeof *pixel);assert(pixel);
    *pixel=size*256+id;return pixel;
}
void list2d_draw(const List2dSet *l,int idx,const Tex2dSet *t,float x,float y)
{
    (void)l;(void)t;
    if(idx==0x12c/4 || idx==0x128/4 || idx==0x124/4){
        assert(x>=0 && x<=234 && y>=0 && y<=130);
        seen_badges++;
    }
    assert(idx!=0x120/4); /* the cursor (and local pictures) never masquerade as a downloaded tag */
}
void gfx_quad(float x,float y,float w,float h,unsigned color)
{ (void)x;(void)y;(void)w;(void)h;(void)color; }
int font_real_source_width(const char *s){ return 12*strlen(s); }
void font_real_draw_xy(float x,float y,float sx,float sy,unsigned color,const char *text)
{(void)x;(void)y;(void)sx;(void)sy;(void)color;assert(text);}
void tex2d_draw_entry(const Tex2d *t,float x,float y,float w,float h,float pu,float pv,
                      unsigned argb,float u0,float v0,float u1,float v1)
{
    int size=(int)(y-32)/144;
    assert(x==32 && y==32+144*size && w==(128<<size) && h==128 && (unsigned)size<3);
    assert(!pu && !pv && !u0 && !v0 && u1==1 && v1==1 && argb==0xffffffff);
    assert(t->px==expected[size]);seen_textures++;drawn_size_mask|=1u<<size;
}
static void draw(const GraffitiGallery *g,const unsigned char *save)
{
    for(int i=0;i<3;i++)expected[i]=g->preview[i].px;
    seen_textures=seen_badges=drawn_size_mask=0;
    graffiti_gallery_draw(g,save,NULL,NULL);
    assert(drawn_size_mask==7 && seen_textures==3);
    screen++;
}

int main(void)
{
    GraffitiNavigation nav={0};
    for(int tick=1;tick<=21;tick++){
        unsigned right=graffiti_menu_directions(&nav,tick==1?PSP_CTRL_RIGHT:0,PSP_CTRL_RIGHT,
                                                 128,128,1.f/30,1)&PSP_CTRL_RIGHT;
        assert(!!right==(tick==1 || tick==15 || tick==18 || tick==21));
    }
    assert(!graffiti_menu_directions(&nav,0,0,128,128,1.f/30,1));
    assert(graffiti_menu_directions(&nav,0,0,192,128,1.f/30,0)==PSP_CTRL_RIGHT);
    assert(!graffiti_menu_directions(&nav,0,0,255,128,1.f/30,0));
    assert(graffiti_menu_directions(&nav,0,0,64,128,1.f/30,0)==PSP_CTRL_LEFT);

    unsigned char save[1024]={0};
    for(int i=0;i<3;i++)save[0x37a+34*i]=1;
    save[0x384]=1;
    GraffitiGallery g;
    graffiti_gallery_open(&g,save);
    assert(loads==3 && g.extra_count==pictures && g.cursor[0]==0);
    draw(&g,save);
    assert(graffiti_gallery_step(&g,PSP_CTRL_CROSS,save)==0 && g.grid && sound==1);
    assert(!graffiti_gallery_step(&g,PSP_CTRL_RIGHT,save) && g.cursor[0]==1 && sound==0);
    int old_sounds=sounds;
    assert(!graffiti_gallery_step(&g,PSP_CTRL_CROSS,save) && loads==3 && sounds==old_sounds);
    assert(!graffiti_gallery_step(&g,PSP_CTRL_LEFT,save));
    assert(!graffiti_gallery_step(&g,PSP_CTRL_DOWN,save) && g.cursor[0]==10 && loads==3);
    assert(*g.preview[0].px==0);
    assert(!graffiti_gallery_step(&g,PSP_CTRL_CROSS,save) && save[0x3e5]==10 && loads==4);
    unsigned short *large=g.preview[1].px,*xl=g.preview[2].px;
    draw(&g,save);
    g.cursor[0]=34;
    assert(!graffiti_gallery_step(&g,PSP_CTRL_CROSS,save) && save[0x3e5]==34 && sound==10);
    assert(!graffiti_gallery_step(&g,PSP_CTRL_RIGHT,save));
    bad_id=GRAFFITI_FIRST_PICTURE;
    assert(!graffiti_gallery_step(&g,PSP_CTRL_CROSS,save) && save[0x3e5]==34 && g.error && imports==1);
    import_error=erase_error=GRAFFITI_ART_TOO_LARGE;
    assert(!graffiti_gallery_step(&g,PSP_CTRL_CROSS,save) && !strcmp(g.error,"TRY A SMALLER JPEG"));
    assert(!graffiti_gallery_step(&g,PSP_CTRL_RTRIGGER,save) && !strcmp(g.error,"TRY A SMALLER JPEG"));
    assert(save[0x3e5]==34 && g.extra[1].erase==0);
    erase_error=0;
    bad_id=-1;
    assert(!graffiti_gallery_step(&g,PSP_CTRL_CROSS,save) && save[0x3e5]==35 && !g.error);
    assert(!graffiti_gallery_step(&g,PSP_CTRL_RTRIGGER,save) && threshold==1 && g.extra[1].erase==1);
    assert(g.preview[1].px==large && g.preview[2].px==xl);
    g.cursor[0]=69;assert(!graffiti_gallery_step(&g,PSP_CTRL_RIGHT,save) && g.cursor[0]==70);
    draw(&g,save);assert(seen_badges==12);
    assert(!graffiti_gallery_step(&g,PSP_CTRL_CIRCLE,save) && !g.grid && sound==3);
    assert(!graffiti_gallery_step(&g,PSP_CTRL_DOWN,save) && g.page==1 && g.cursor[1]==0);
    assert(graffiti_gallery_step(&g,PSP_CTRL_START,save)==2);
    graffiti_gallery_close(&g);
    assert(!g.preview[0].px && !g.extra);
    graffiti_gallery_open(&g,save);
    assert(g.cursor[0]==35 && *g.preview[0].px==35);
    graffiti_gallery_close(&g);
    assert(screen==3);
    puts("Gallery previews, navigation, selection, rejection, badges, paging and erase passed.");
}
