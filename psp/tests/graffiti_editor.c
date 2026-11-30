/* Exercise the PSP controller state machine and pixels presented to the
   library. Render/audio calls are idle during this host-only fixture. */
#include <assert.h>
#include <stddef.h>
static void sceKernelDcacheWritebackRange(void *p,size_t size){(void)p;(void)size;}
#include "../src/graffiti_editor.c"

static unsigned short tiles[512*512];
static Tex2dSet atlases;
static List2dSet lists;
static int stored,fail,save_calls;
static unsigned last_size;
static unsigned short saved[256*128];
static char last_name[32];

int audio_menu_sound(int program){return 0;}
void gfx_quad(float x,float y,float w,float h,unsigned color){}
void list2d_draw(const List2dSet *l,int i,const Tex2dSet *t,float x,float y){}
void tex2d_draw_entry(const Tex2d *t,float x,float y,float w,float h,float px,float py,unsigned c,float u,float v,float u1,float v1){}
void font_real_draw_xy(float x,float y,float sx,float sy,unsigned c,const char *text){}
int graffiti_glyph_mask(int jp,int member,unsigned shape,unsigned char pixels[4096])
{
    assert(member>=0 && member<(jp?72:61) && shape<5);
    memset(pixels,0,4096);
    for(int y=8;y<56;y++)for(int x=12;x<50;x++)pixels[y*64+x]=255;
    return 0;
}
int graffiti_art_has_design(unsigned size){return stored;}
int graffiti_art_save(unsigned size,const char *name,const unsigned short *pixels)
{
    save_calls++;if(fail)return -1;
    stored=1;last_size=size;snprintf(last_name,sizeof last_name,"%s",name);
    memcpy(saved,pixels,graffiti_texture_bytes(size));return GRAFFITI_EDITOR_ID;
}
static void frame(void){graffiti_editor_draw(&lists,&atlases);}
static int tap(unsigned key)
{
    int r=graffiti_editor_step(key,key,128,128);
    if(!r){frame();assert(graffiti_editor_step(0,0,128,128)==0);}
    return r;
}
static void route_key(int x,int y)
{
    /* A production action is used here. Grid navigation is tested separately. */
    ed.key_x=x;ed.key_y=y;assert(tap(PSP_CTRL_CROSS)==0);
}
int main(void)
{
    atlases.n=6;atlases.t[4]=(Tex2d){tiles,512,512};atlases.t[5]=atlases.t[4];
    lists.data=(unsigned char *)&lists;
    for(int y=0;y<512;y++)for(int x=0;x<512;x++)tiles[y*512+x]=x<64?0xff10:0xf33f;

    graffiti_editor_begin();frame();
    assert(tap(PSP_CTRL_CROSS)==0 && ed.mode==KEYBOARD);
    assert(tap(PSP_CTRL_CROSS)==0 && ed.word.count==1 && ed.word.letters[0].member==14);
    assert(tap(PSP_CTRL_RIGHT)==0 && ed.key_x==1);
    assert(tap(PSP_CTRL_CROSS)==0 && ed.word.count==2 && ed.word.letters[1].member==15);
    /* Insert, erase and undo in the middle of a mixed-language word. */
    route_key(6,0);route_key(3,0);route_key(0,2);route_key(8,4);
    assert(ed.word.count==3 && ed.word.letters[1].japanese && ed.word.letters[1].member==13);
    route_key(12,0);assert(ed.word.count==2);
    tap(PSP_CTRL_SQUARE);assert(ed.word.count==3 && ed.word.letters[1].member==13);
    route_key(5,2);route_key(9,4);assert(ed.word.letters[2].member==40);
    for(int i=0;i<6;i++)route_key(1,2);
    assert(ed.word.count==7 && ed.word.insertion==6);
    route_key(13,4);assert(ed.mode==TEXT_TOOLS);
    tap(PSP_CTRL_CROSS);assert(ed.editing && ed.text_tool==SHAPE);
    graffiti_editor_step(0,0,255,128);frame();
    for(int i=0;i<ed.word.count;i++)assert(ed.word.letters[i].shape==1);
    tap(PSP_CTRL_TRIANGLE);assert(ed.word.letters[0].shape==0);
    tap(PSP_CTRL_CROSS);assert(!ed.editing);
    ed.text_tool=ROTATION;tap(PSP_CTRL_CROSS);
    graffiti_editor_step(0,0,255,128);assert(ed.word.yaw>0);
    tap(PSP_CTRL_RIGHT);graffiti_editor_step(0,0,255,128);
    assert(ed.word.letters[0].yaw>0 && ed.word.letters[1].yaw==0);
    tap(PSP_CTRL_CROSS);
    ed.text_tool=PATTERN;tap(PSP_CTRL_CROSS);tap(PSP_CTRL_RIGHT);
    assert(ed.word.letters[0].pattern==1);
    tap(PSP_CTRL_CROSS);ed.text_tool=TO_PAINT;tap(PSP_CTRL_CROSS);
    assert(ed.mode==PAINT_TOOLS && ed.editing);
    tap(PSP_CTRL_RTRIGGER);int center=64*128+64;
    assert(ed.paint[center]==ed.rgb && ed.canvas[center]==ed.rgb);
    tap(PSP_CTRL_SQUARE);tap(PSP_CTRL_RTRIGGER);assert(ed.paint[center]==0);
    tap(PSP_CTRL_TRIANGLE);assert(ed.paint[center]==ed.rgb);
    tap(PSP_CTRL_CROSS);ed.paint_tool=LAYER;tap(PSP_CTRL_CROSS);
    assert(!ed.over && (!ed.text[center] || ed.canvas[center]==ed.text[center]));
    ed.paint_tool=ZOOM;tap(PSP_CTRL_CROSS);assert(ed.zoom==2);
    tap(PSP_CTRL_CROSS);assert(ed.zoom==4);tap(PSP_CTRL_CROSS);assert(ed.zoom==1);
    ed.paint_tool=ERASE_ALL;tap(PSP_CTRL_CROSS);tap(PSP_CTRL_CROSS);assert(ed.paint[center]);
    tap(PSP_CTRL_CROSS);tap(PSP_CTRL_LEFT);tap(PSP_CTRL_CROSS);
    assert(!ed.paint[center] && !ed.undo_kind);
    tap(PSP_CTRL_SELECT);fail=1;tap(PSP_CTRL_CROSS);assert(ed.mode==PAINT_TOOLS && ed.message && !stored);
    fail=0;tap(PSP_CTRL_SELECT);assert(tap(PSP_CTRL_CROSS)==1 && stored && last_size==0);
    assert(strstr(last_name,"AGA") && save_calls==2);
    for(unsigned size=1;size<3;size++){
        graffiti_editor_begin();frame();
        for(unsigned i=0;i<size;i++)tap(PSP_CTRL_RIGHT);
        tap(PSP_CTRL_CROSS);tap(PSP_CTRL_TRIANGLE);tap(PSP_CTRL_LTRIGGER);
        tap(PSP_CTRL_SELECT);assert(!ed.yes);tap(PSP_CTRL_CROSS);assert(save_calls==1+(int)size);
        tap(PSP_CTRL_SELECT);tap(PSP_CTRL_LEFT);assert(tap(PSP_CTRL_CROSS)==1);
        assert(last_size==size && !strcmp(last_name,"Original Graffiti") && saved[64*256+128]);
    }
    graffiti_editor_begin();frame();tap(PSP_CTRL_CROSS);tap(PSP_CTRL_CIRCLE);
    tap(PSP_CTRL_CROSS);assert(ed.mode==KEYBOARD);assert(tap(PSP_CTRL_START)==2);
    graffiti_editor_end();puts("graffiti editor checks passed");return 0;
}
