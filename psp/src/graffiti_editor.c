#include "graffiti_editor.h"
#include "graffiti_glyph.h"
#include "graffiti_texture_size.h"
#include "graffiti_library.h"
#include "audio.h"
#include "font.h"
#include "gfx.h"
#include <pspctrl.h>
#include <pspkernel.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIZE_PICK, KEYBOARD, TEXT_TOOLS, PAINT_TOOLS };
enum { POSITION, SCALE, ROTATION, LENS, PATTERN, SHAPE, TO_PAINT, TO_KEYBOARD, SAVE_TEXT, UNDO_TEXT };
enum { PALETTE, ERASER, ERASE_ALL, ZOOM, LAYER, TO_TEXT, SAVE_PAINT };
enum { NO_PROMPT, SAVE_PROMPT, RESET_PROMPT, CLEAR_PROMPT };
enum { KEY_ENG=-2, KEY_JPN=-3, KEY_LEFT=-4, KEY_RIGHT=-5, KEY_DELETE=-6,
       KEY_BACK=-7, KEY_NEXT=-8, KEY_PAINT=-9, VOICED=-10, SEMIVOICED=-11, EMPTY=-1 };
enum { MAX_LETTERS=7, GLYPH_SIDE=64, PATTERN_COUNT=128 };

typedef struct {
    unsigned char japanese, member, shape, pattern;
    float x, y, z, sx, sy, pitch, yaw, angle, lens;
} Letter;

typedef struct {
    Letter letters[MAX_LETTERS];
    int count, insertion;
    float pitch, yaw, angle;
} Word;

typedef struct {
    int mode, size, width, key_x, key_y, japanese, text_tool, paint_tool;
    int editing, selected_letter, zoom, over, stroke, dirty_art, dirty_text;
    int prompt, yes, replacing, undo_kind, held_age, rgb, palette_channel, shape_motion, before_transform;
    unsigned repeat_dir;
    float cursor_x, cursor_y;
    Word word, previous_word;
    unsigned short *paint, *canvas, *previous_paint, *text;
    unsigned char *masks;
    int mask_key[MAX_LETTERS];
    const Tex2dSet *textures;
    const char *message;
} Editor;

static Editor ed;

/* AFS member numbers in FONT3DE and FONT3DJ, in the same order as the
   actual E_MARKEDIT keyboard. Values on the last two Japanese keys modify
   the preceding kana, just as on a Japanese keyboard. */
static const signed char english[4][15]={
    {1,2,3,4,5,6,7,8,9,0,-1,-1,-1,-1,-1},
    {14,15,19,22,27,28,29,32,35,36,-1,-1,-1,-1,-1},
    {37,38,39,41,45,46,47,48,49,50,-1,18,31,KEY_BACK,KEY_BACK},
    {55,56,57,58,59,60,-1,-1,-1,-1,KEY_PAINT,KEY_PAINT,KEY_PAINT,KEY_NEXT,KEY_NEXT}
};
static const signed char kana[4][15]={
    {0,22,60,11,39,33,35,38,34,37,45,47,49,46,48},
    {23,25,27,24,26,18,20,12,19,21,61,62,36,-1,-1},
    {50,52,54,51,53,28,30,32,29,31,65,18,31,KEY_BACK,KEY_BACK},
    {55,57,59,56,58,63,66,64,VOICED,SEMIVOICED,KEY_PAINT,KEY_PAINT,KEY_PAINT,KEY_NEXT,KEY_NEXT}
};
static const char *const kana_names[]={
    "A","BA","BE","BI","BO","BU","DA","DE","DI","DO","DU","E","FU","GA","GE","GI","GO","GU","HA","HE",
    "HI","HO","I","KA","KE","KI","KO","KU","MA","ME","MI","MO","MU","NA","NE","NI","N","NO","NU","O",
    "PA","PE","PI","PO","PU","RA","RE","RI","RO","RU","SA","SE","SHI","SO","SU","TA","TE","CHI","TO",
    "TSU","U","WA","WO","YA","YO","-","YU","ZA","ZE","JI","ZO","ZU"
};
static const signed char base_kana[20]={23,25,27,24,26,50,52,54,51,53,55,57,59,56,58,18,20,12,19,21};
static const signed char voiced_kana[20]={13,15,17,14,16,67,69,71,68,70,6,8,10,7,9,1,3,5,2,4};
static const signed char semi_kana[5]={40,42,44,41,43};
static const unsigned directions=PSP_CTRL_UP|PSP_CTRL_DOWN|PSP_CTRL_LEFT|PSP_CTRL_RIGHT;

static int clampi(int n,int low,int high){return n<low?low:n>high?high:n;}
static float clampf(float n,float low,float high){return n<low?low:n>high?high:n;}
static unsigned short rgb444(int r,int g,int b){return 0xf000|(b<<8)|(g<<4)|r;}

static void clear_workspace(void)
{
    gfx_wait_idle();
    free(ed.paint);free(ed.canvas);free(ed.previous_paint);free(ed.text);free(ed.masks);
    ed.paint=ed.canvas=ed.previous_paint=ed.text=NULL;ed.masks=NULL;
}
void graffiti_editor_end(void){clear_workspace();memset(&ed,0,sizeof ed);}
void graffiti_editor_begin(void)
{
    graffiti_editor_end();
    ed.key_y=2;ed.zoom=1;ed.over=1;ed.rgb=rgb444(15,4,0);
}
static int new_canvas(void)
{
    int width=(int)graffiti_texture_width(ed.size);
    size_t bytes=width*128*sizeof(unsigned short);
    clear_workspace();
    ed.paint=calloc(1,bytes);ed.text=calloc(1,bytes);ed.previous_paint=malloc(bytes);
    ed.canvas=memalign(16,bytes);ed.masks=malloc(MAX_LETTERS*GLYPH_SIDE*GLYPH_SIDE);
    if(!ed.paint||!ed.previous_paint||!ed.canvas||!ed.text||!ed.masks){
        clear_workspace();ed.message="Not enough memory to create graffiti.";return 0;
    }
    memset(ed.mask_key,-1,sizeof ed.mask_key);memset(&ed.word,0,sizeof ed.word);
    memset(ed.canvas,0,bytes);ed.width=width;ed.cursor_x=width*.5f;ed.cursor_y=64;
    ed.mode=KEYBOARD;ed.key_x=0;ed.key_y=2;ed.editing=ed.undo_kind=ed.japanese=0;
    ed.dirty_art=ed.dirty_text=1;ed.message=NULL;ed.zoom=1;ed.over=1;ed.selected_letter=0;
    ed.text_tool=SHAPE;ed.paint_tool=ed.shape_motion=0;return 1;
}
static void word_snapshot(void){ed.previous_word=ed.word;ed.undo_kind=1;}
static void paint_snapshot(void){memcpy(ed.previous_paint,ed.paint,ed.width*128*sizeof *ed.paint);ed.undo_kind=2;}
static void undo(void)
{
    if(ed.undo_kind==1){
        ed.word=ed.previous_word;ed.dirty_art=ed.dirty_text=1;
        ed.selected_letter=clampi(ed.selected_letter,0,ed.word.count+1);
    }else if(ed.undo_kind==2){
        unsigned short *temp=ed.paint;ed.paint=ed.previous_paint;ed.previous_paint=temp;ed.dirty_art=1;
    }
    ed.undo_kind=ed.stroke=0;
}
static void save_name(char out[32])
{
    static const char row_chars[][16]={"1234567890","ABCDEFGHIJ","KLMNOPQRST !?","UVWXYZ"};
    size_t offset=0;
    for(int i=0;i<ed.word.count;i++){
        Letter *l=ed.word.letters+i;
        if(l->japanese)offset+=(size_t)snprintf(out+offset,32-offset,"%s",kana_names[l->member]);
        else for(int y=0;y<4;y++)for(int x=0;row_chars[y][x];x++)
            if(english[y][x]==l->member){out[offset++]=row_chars[y][x];out[offset]=0;}
    }
    if(!offset)strcpy(out,"Original Graffiti");
}
#include "graffiti_editor_canvas.inc"

static unsigned nav_input(unsigned pressed,unsigned held,int lx,int ly,int analog)
{
    unsigned dir=held&directions;
    if(analog && !dir){
        int x=lx-128,y=ly-128;
        if(abs(x)>48 && abs(x)>=abs(y))dir=x<0?PSP_CTRL_LEFT:PSP_CTRL_RIGHT;
        else if(abs(y)>48)dir=y<0?PSP_CTRL_UP:PSP_CTRL_DOWN;
    }
    if(dir!=ed.repeat_dir){ed.repeat_dir=dir;ed.held_age=0;return (pressed&directions)|dir;}
    if(!dir)return pressed&directions;
    if(ed.held_age<17)ed.held_age++;
    if(ed.held_age==17){ed.held_age=13;return dir;}
    return pressed&directions;
}
static void prompt(int type)
{
    ed.prompt=type;
    ed.replacing=type==SAVE_PROMPT && graffiti_art_has_design(ed.size);
    ed.yes=type==SAVE_PROMPT && !ed.replacing;
    ed.stroke=0;ed.message=NULL;
}
static int handle_prompt(unsigned pressed,unsigned nav)
{
    if(nav&(PSP_CTRL_LEFT|PSP_CTRL_RIGHT)){ed.yes=!ed.yes;audio_menu_sound(0);}
    if(pressed&PSP_CTRL_CIRCLE){ed.prompt=0;audio_menu_sound(3);return 0;}
    if(!(pressed&PSP_CTRL_CROSS))return 0;
    int action=ed.prompt;ed.prompt=0;audio_menu_sound(1);
    if(!ed.yes)return 0;
    if(action==RESET_PROMPT){clear_workspace();ed.mode=SIZE_PICK;ed.editing=0;ed.message=NULL;return 0;}
    if(action==CLEAR_PROMPT){
        memset(ed.paint,0,ed.width*128*sizeof *ed.paint);ed.dirty_art=1;ed.undo_kind=0;return 0;
    }
    if(action==SAVE_PROMPT){
        char name[32]={0};
        if(ed.dirty_art||ed.dirty_text){
            gfx_wait_idle();
            if(!compose_canvas())return 0;
        }
        save_name(name);
        if(graffiti_art_save(ed.size,name,ed.canvas)>=34)return 1;
        ed.message="Save failed. Check the Memory Stick and retry.";
    }
    return 0;
}
static int key_action(int x,int y)
{
    static const int top[]={KEY_ENG,KEY_JPN,KEY_LEFT,KEY_RIGHT,KEY_DELETE};
    return y==0?top[x/3]:(ed.japanese?kana:english)[y-1][x];
}
static int key_origin(int x,int y)
{
    if(y==0)return (x/3)*3;
    if(y>=3 && x>=13)return 13;
    if(y==4 && x>=10)return 10;
    return x;
}
static int key_width(void)
{
    if(!ed.key_y || (ed.key_y==4 && ed.key_x==10))return 3;
    return ed.key_y>=3 && ed.key_x==13?2:1;
}
static void move_key(unsigned nav)
{
    int x=ed.key_x,y=ed.key_y,dx=(nav&PSP_CTRL_RIGHT)?1:(nav&PSP_CTRL_LEFT)?-1:0;
    int dy=(nav&PSP_CTRL_DOWN)?1:(nav&PSP_CTRL_UP)?-1:0;
    if(dx){
        x+=dx>0?key_width():-1;
        while(x>=0 && x<15 && key_action(x,y)==EMPTY)x+=dx;
        if(x<0 || x>=15)return;
    }else if(dy){
        y+=dy;if(y<0 || y>4)return;
        if(key_action(x,y)==EMPTY){
            int d;for(d=1;d<15;d++){
                if(x-d>=0 && key_action(x-d,y)!=EMPTY){x-=d;break;}
                if(x+d<15 && key_action(x+d,y)!=EMPTY){x+=d;break;}
            }
        }
    }else return;
    ed.key_x=key_origin(x,y);ed.key_y=y;audio_menu_sound(0);
}
static void modify_kana(int semivoiced)
{
    int i=ed.word.insertion-1;if(i<0)return;
    Letter *l=ed.word.letters+i;if(!l->japanese)return;
    for(int k=0;k<20;k++){
        int semi=k<15?-1:semi_kana[k-15];
        if(l->member!=base_kana[k] && l->member!=voiced_kana[k] && l->member!=semi)continue;
        if(semivoiced && semi<0)return;
        int target=semivoiced?semi:voiced_kana[k];
        word_snapshot();l->member=l->member==target?base_kana[k]:target;ed.dirty_text=1;return;
    }
}
static void edit_key(void)
{
    int key=key_action(ed.key_x,ed.key_y);
    if(key==KEY_ENG || key==KEY_JPN){ed.japanese=key==KEY_JPN;return;}
    if(key==KEY_LEFT || key==KEY_RIGHT){ed.word.insertion=clampi(ed.word.insertion+(key==KEY_RIGHT?1:-1),0,ed.word.count);return;}
    if(key==KEY_BACK){prompt(RESET_PROMPT);return;}
    if(key==KEY_NEXT || key==KEY_PAINT){ed.mode=key==KEY_PAINT?PAINT_TOOLS:TEXT_TOOLS;ed.editing=ed.mode==PAINT_TOOLS;return;}
    if(key==VOICED || key==SEMIVOICED){modify_kana(key==SEMIVOICED);return;}
    if(key==KEY_DELETE){
        if(ed.word.insertion){
            word_snapshot();int index=--ed.word.insertion;ed.word.count--;
            memmove(ed.word.letters+index,ed.word.letters+index+1,(ed.word.count-index)*sizeof(Letter));
            ed.dirty_text=1;
        }
        return;
    }
    if(key<0 || ed.word.count==MAX_LETTERS)return;
    word_snapshot();
    int index=ed.word.insertion++;
    memmove(ed.word.letters+index+1,ed.word.letters+index,(ed.word.count-index)*sizeof(Letter));
    int is_kana=ed.japanese && !(ed.key_y==3 && (ed.key_x==11||ed.key_x==12));
    ed.word.letters[index]=(Letter){.japanese=is_kana,.member=key,.sx=1.f,.sy=1.f};
    ed.word.count++;ed.dirty_text=1;
}
static float axis(int raw)
{
    int d=raw-128;if(abs(d)<22)return 0.f;
    return (d<0?d+21:d-21)/106.f;
}
static void shape_text(float ax,float ay,int triggers,unsigned nav)
{
    int repeat=0;
    if(ed.text_tool==SHAPE){
        if(fabsf(ax)+fabsf(ay)>.35f){
            if(!ed.shape_motion)repeat=fabsf(ax)>fabsf(ay)?(ax>0?1:-1):(ay>0?1:-1);
            ed.shape_motion=(ed.shape_motion+1)%12;
        }else ed.shape_motion=0;
    }
    if(ed.text_tool==PATTERN){
        repeat=(nav&PSP_CTRL_RIGHT)?1:(nav&PSP_CTRL_LEFT)?-1:(nav&PSP_CTRL_DOWN)?8:(nav&PSP_CTRL_UP)?-8:0;
    }
    /* 0 selects the entire word. Rotation also offers Abc, which turns each
       letter around its own centre instead of rotating the baseline. */
    int changing=ed.text_tool==PATTERN || ed.text_tool==SHAPE ? repeat!=0 : ax!=0.f || ay!=0.f || triggers!=0;
    if(!changing)return;
    if(ed.before_transform){word_snapshot();ed.before_transform=0;}
    int group=ed.selected_letter==0;
    int per_letter=ed.text_tool==ROTATION && ed.selected_letter==ed.word.count+1;
    if(group && ed.text_tool==ROTATION){
        ed.word.yaw+=ax*.035f;ed.word.pitch+=ay*.035f;ed.word.angle+=triggers*.04f;ed.dirty_text=1;
        return;
    }
    for(int i=0;i<ed.word.count;i++){
        if(!group && !per_letter && ed.selected_letter!=i+1)continue;
        Letter *letter=ed.word.letters+i;
        switch(ed.text_tool){
        case SHAPE: if(repeat)letter->shape=(letter->shape+5+repeat)%5;break;
        case PATTERN: if(repeat)letter->pattern=(letter->pattern+PATTERN_COUNT+repeat)%PATTERN_COUNT;break;
        case POSITION:
            letter->x=clampf(letter->x+ax*.8f,-500,500);letter->y=clampf(letter->y+ay*.8f,-125,125);
            letter->z=clampf(letter->z+triggers*2.f,-240,240);break;
        case SCALE:
            letter->sx=clampf(letter->sx+(ax+triggers)*.02f,.15f,4.f);
            letter->sy=clampf(letter->sy+(-ay+triggers)*.02f,.15f,4.f);break;
        case ROTATION:
            letter->yaw+=ax*.035f;letter->pitch+=ay*.035f;letter->angle+=triggers*.04f;break;
        case LENS: letter->lens=clampf(letter->lens+ax*.009f+ay*.005f,-.65f,.65f);break;
        }
    }
    ed.dirty_text=1;
}
static void text_input(unsigned pressed,unsigned held,unsigned nav,int lx,int ly)
{
    if(pressed&PSP_CTRL_SELECT){prompt(SAVE_PROMPT);return;}
    if(pressed&PSP_CTRL_TRIANGLE){undo();ed.before_transform=1;return;}
    if(ed.editing){
        if(pressed&(PSP_CTRL_CROSS|PSP_CTRL_CIRCLE)){ed.editing=0;audio_menu_sound(1);return;}
        int max=ed.word.count+(ed.text_tool==ROTATION);
        int delta=ed.text_tool==PATTERN?
            ((pressed&PSP_CTRL_RTRIGGER)!=0)-((pressed&PSP_CTRL_LTRIGGER)!=0):
            ((nav&PSP_CTRL_RIGHT)!=0)-((nav&PSP_CTRL_LEFT)!=0);
        if(delta){ed.selected_letter=(ed.selected_letter+max+1+delta)%(max+1);audio_menu_sound(0);}
        shape_text(axis(lx),axis(ly),((held&PSP_CTRL_RTRIGGER)!=0)-((held&PSP_CTRL_LTRIGGER)!=0),nav);
        return;
    }
    int delta=(nav&PSP_CTRL_RIGHT)?1:(nav&PSP_CTRL_LEFT)?-1:0;
    if(delta){ed.text_tool=(ed.text_tool+10+delta)%10;audio_menu_sound(0);}
    if(nav&PSP_CTRL_DOWN){ed.text_tool=UNDO_TEXT;audio_menu_sound(0);}
    if(nav&PSP_CTRL_UP && ed.text_tool==UNDO_TEXT){ed.text_tool=SAVE_TEXT;audio_menu_sound(0);}
    if(pressed&PSP_CTRL_CIRCLE){ed.mode=KEYBOARD;audio_menu_sound(3);return;}
    if(!(pressed&PSP_CTRL_CROSS))return;
    audio_menu_sound(1);
    if(ed.text_tool==SAVE_TEXT)prompt(SAVE_PROMPT);
    else if(ed.text_tool==TO_PAINT){ed.mode=PAINT_TOOLS;ed.paint_tool=PALETTE;ed.editing=1;}
    else if(ed.text_tool==TO_KEYBOARD)ed.mode=KEYBOARD;
    else if(ed.text_tool==UNDO_TEXT)undo();
    else if(ed.word.count){ed.before_transform=1;ed.editing=1;ed.selected_letter=0;ed.shape_motion=0;}
}
static void paint_input(unsigned pressed,unsigned held,unsigned nav,int lx,int ly)
{
    if(pressed&PSP_CTRL_SELECT){prompt(SAVE_PROMPT);return;}
    if(pressed&PSP_CTRL_TRIANGLE){undo();return;}
    if(pressed&PSP_CTRL_SQUARE){ed.paint_tool=ed.paint_tool==ERASER?PALETTE:ERASER;ed.editing=1;ed.stroke=0;return;}
    if(ed.editing){
        if(pressed&(PSP_CTRL_CROSS|PSP_CTRL_CIRCLE)){ed.editing=ed.stroke=0;audio_menu_sound(1);return;}
        if(ed.paint_tool==PALETTE){
            if(nav&PSP_CTRL_LEFT)ed.palette_channel=(ed.palette_channel+2)%3;
            if(nav&PSP_CTRL_RIGHT)ed.palette_channel=(ed.palette_channel+1)%3;
            int delta=(nav&PSP_CTRL_UP)?1:(nav&PSP_CTRL_DOWN)?-1:0;
            int shift=ed.palette_channel*4,c=(ed.rgb>>shift)&15;
            ed.rgb=(ed.rgb&~(15<<shift)) | (clampi(c+delta,0,15)<<shift);
        }
        float old_x=ed.cursor_x,old_y=ed.cursor_y;
        ed.cursor_x=clampf(old_x+axis(lx)*(ed.size==2?1.25f:2.5f)/ed.zoom,0.f,ed.width-1);
        ed.cursor_y=clampf(old_y+axis(ly)*2.5f/ed.zoom,0.f,127.f);
        if(held&(PSP_CTRL_LTRIGGER|PSP_CTRL_RTRIGGER)){
            if(!ed.stroke)paint_snapshot();
            ed.stroke=1;paint_line(old_x,old_y,ed.cursor_x,ed.cursor_y,(held&PSP_CTRL_RTRIGGER)?8:2);
        }else ed.stroke=0;
        return;
    }
    int delta=(nav&PSP_CTRL_RIGHT)?1:(nav&PSP_CTRL_LEFT)?-1:0;
    if(delta){ed.paint_tool=(ed.paint_tool+7+delta)%7;audio_menu_sound(0);}
    if(pressed&PSP_CTRL_CIRCLE){ed.mode=ed.word.count?TEXT_TOOLS:KEYBOARD;audio_menu_sound(3);return;}
    if(!(pressed&PSP_CTRL_CROSS))return;
    audio_menu_sound(1);
    switch(ed.paint_tool){
    case PALETTE:case ERASER:ed.editing=1;ed.stroke=0;break;
    case ERASE_ALL:prompt(CLEAR_PROMPT);break;
    case ZOOM:ed.zoom=ed.zoom==4?1:ed.zoom*2;break;
    case LAYER:ed.over=!ed.over;ed.dirty_art=1;break;
    case TO_TEXT:ed.mode=ed.word.count?TEXT_TOOLS:KEYBOARD;break;
    case SAVE_PAINT:prompt(SAVE_PROMPT);break;
    }
}
int graffiti_editor_step(unsigned pressed,unsigned held,int lx,int ly)
{
    unsigned nav=nav_input(pressed,held,lx,ly,!ed.editing||ed.prompt);
    if(ed.prompt)return handle_prompt(pressed,nav);
    if(pressed&PSP_CTRL_START){audio_menu_sound(3);return 2;}
    if(ed.message && pressed)ed.message=NULL;
    switch(ed.mode){
    case SIZE_PICK:
        if(nav&PSP_CTRL_LEFT){ed.size=clampi(ed.size-1,0,2);audio_menu_sound(0);}
        else if(nav&PSP_CTRL_RIGHT){ed.size=clampi(ed.size+1,0,2);audio_menu_sound(0);}
        if(pressed&PSP_CTRL_CIRCLE){audio_menu_sound(3);return 1;}
        if(pressed&PSP_CTRL_CROSS){audio_menu_sound(1);new_canvas();}
        break;
    case KEYBOARD:
        if(pressed&PSP_CTRL_CIRCLE){prompt(RESET_PROMPT);break;}
        if(pressed&PSP_CTRL_TRIANGLE){ed.mode=PAINT_TOOLS;ed.paint_tool=PALETTE;ed.editing=1;break;}
        if(pressed&PSP_CTRL_SQUARE){undo();break;}
        move_key(nav);
        if(pressed&PSP_CTRL_CROSS){edit_key();audio_menu_sound(1);}
        break;
    case TEXT_TOOLS:text_input(pressed,held,nav,lx,ly);break;
    case PAINT_TOOLS:paint_input(pressed,held,nav,lx,ly);break;
    }
    return 0;
}
#include "graffiti_editor_draw.inc"
