/* All UI coordinates below are on the original 640x480 menu canvas. */
static void bank_list(const List2dSet *lists,int offset,float ox,float oy)
{list2d_draw(lists,offset/4,ed.textures,ox,oy);}
static void rect(float x,float y,float w,float h,unsigned color)
{gfx_quad(x*.75f,y*(272.f/480.f),w*.75f,h*(272.f/480.f),color);}
static void label(float x,float y,unsigned color,const char *s)
{font_real_draw_xy(x*.75f,y*(272.f/480.f),.75f,272.f/480.f,color,s);}
static void canvas_view(void)
{
    if(!compose_canvas())return;
    Tex2d canvas={ed.canvas,ed.width,128};
    float maxh=ed.mode==KEYBOARD?164.f:238.f,aspect=(float)(1<<ed.size);
    /* UI artwork follows the original menu layout. Keep the editable
       image square in display pixels so the brush and lettering have the
       same proportions here and on the finished tag. */
    float menu_aspect=aspect*(272.f/480.f)/.75f;
    float w=fminf(552.f,maxh*menu_aspect),h=w/menu_aspect;
    float x=320.f-w*.5f,y=(ed.mode==KEYBOARD?163.f:191.f)-h*.5f;
    float z=ed.mode==PAINT_TOOLS?ed.zoom:1.f;
    float u=clampf((ed.cursor_x+.5f)/ed.width-.5f/z,0.f,1.f-1.f/z);
    float v=clampf((ed.cursor_y+.5f)/128.f-.5f/z,0.f,1.f-1.f/z);
    rect(x-1,y-1,w+2,h+2,0xff404040);rect(x,y,w,h,0xff999999);
    tex2d_draw_entry(&canvas,x,y,w,h,0,0,0xffffffffu,u,v,u+1.f/z,v+1.f/z);
    if(ed.mode==PAINT_TOOLS && ed.editing){
        float cx=x+((ed.cursor_x+.5f)/ed.width-u)*z*w,cy=y+((ed.cursor_y+.5f)/128.f-v)*z*h;
        rect(cx-6,cy-1,13,3,0xff171717);rect(cx-1,cy-6,3,13,0xff171717);
        rect(cx-5,cy,11,1.5f,0xffffffff);rect(cx,cy-5,1.5f,11,0xffffffff);
    }
}
static void draw_keyboard(const List2dSet *l)
{
    bank_list(l,0x18,0,0);bank_list(l,ed.japanese?0x48:0x38,0,0);
    float x=65.f+34*ed.key_x,y=268.f+34*ed.key_y;
    rect(x+1,y+1,key_width()*34-3,31,0xff00d826);
    bank_list(l,ed.japanese?0x98:0x94,0,0);canvas_view();
    char text[60];snprintf(text,sizeof text,"Letter %d / 7",clampi(ed.word.insertion+1,1,7));
    label(155,34,0xffffffff,text);
    label(317,34,0xffffffff,"TRI: Paint     SQ: Undo");
}
static void draw_text(const List2dSet *l)
{
    static const char *const names[]={"Move","Size","Rotate","Lens","Pattern","Shape","Paint","Keyboard","Save","Undo"};
    static const int xs[]={38,78,118,158,198,251,368,470,537,537};
    static const int widths[]={39,39,39,39,39,96,101,66,66,66};
    bank_list(l,0x24,0,0);bank_list(l,0x50,0,0);
    rect(251,327,96,33,0xffffffff);
    rect(xs[ed.text_tool]+1,ed.text_tool==UNDO_TEXT?411:328,widths[ed.text_tool]-2,31,0xff00d826);
    bank_list(l,0x70,0,0);label(263,332,0xff151515,"SHAPE");
    canvas_view();label(150,34,0xffffffff,names[ed.text_tool]);
    if(ed.editing){
        char s[52];
        if(ed.selected_letter==0)strcpy(s,"All letters");
        else if(ed.selected_letter>ed.word.count)strcpy(s,"Each letter");
        else snprintf(s,sizeof s,"Letter %d",ed.selected_letter);
        label(43,376,0xff161616,s);
        label(43,412,0xff161616,ed.text_tool==PATTERN?"Pad: pattern  L/R: letter  X: done":"Pad: letter    Stick + L/R: adjust");
        if(ed.text_tool==PATTERN && ed.word.count){
            int selected=ed.selected_letter?ed.selected_letter-1:0;
            int index=ed.word.letters[clampi(selected,0,ed.word.count-1)].pattern;
            float u=(index%8)/8.f,v=(index%64/8)/8.f;
            tex2d_draw_entry(&ed.textures->t[4+index/64],418,371,40,40,0,0,0xffffffff,u,v,u+.125f,v+.125f);
        }
    }else label(43,379,0xff161616,"Pad: tool    X: enter    TRI: undo");
}
static void draw_paint(const List2dSet *l)
{
    static const char *const names[]={"Spray","Erase","Erase all","Zoom","Layer","Keyboard","Save"};
    static const int xs[]={38,105,172,239,333,368,537},widths[]={66,66,66,66,34,101,66};
    bank_list(l,0x30,0,0);bank_list(l,0xc0,0,0);bank_list(l,ed.over?0xc8:0xd4,0,0);
    rect(xs[ed.paint_tool]+1,328,widths[ed.paint_tool]-2,31,0xff00d826);
    if(ed.paint_tool==LAYER)bank_list(l,ed.over?0xd0:0xdc,0,0);
    bank_list(l,0xe0,0,0);canvas_view();
    label(150,34,0xffffffff,names[ed.paint_tool]);
    if(ed.editing){
        if(ed.paint_tool==PALETTE){
            unsigned col=GCOLOR((ed.rgb&15)*17,((ed.rgb>>4)&15)*17,((ed.rgb>>8)&15)*17,255);
            rect(43,379,34,33,col);
            for(int i=0;i<3;i++){
                char value[16];snprintf(value,sizeof value,"%c %02d","RGB"[i],(ed.rgb>>(i*4))&15);
                if(ed.palette_channel==i)rect(87+72*i,379,68,30,0xff42d662);
                label(92+72*i,382,0xff151515,value);
            }
        }
        label(43,416,0xff101010,ed.paint_tool==ERASER?"L/R: erase    Stick: move    X: tools":"L/R: spray    Stick: move    X: tools");
    }else{
        char info[64];snprintf(info,sizeof info,"Zoom x%d    Paint %s text",ed.zoom,ed.over?"over":"under");
        label(43,379,0xff111111,info);
        label(43,413,0xff111111,"X: enter    SQ: eraser    TRI: undo");
    }
}
void graffiti_editor_draw(const List2dSet *l,const Tex2dSet *textures)
{
    ed.textures=textures;
    if(!l||!l->data||!textures||textures->n<6){
        label(42,125,0xffffffff,"Could not open the graffiti editor assets.");return;
    }
    bank_list(l,0x14,0,0);bank_list(l,0x10,0,0);
    if(ed.mode==SIZE_PICK){
        bank_list(l,0x148,0,0);bank_list(l,0x14c,131.f*ed.size,0);
        bank_list(l,0x154,0,0);
        bank_list(l,ed.size==0?0x15c:ed.size==1?0x158:0x160,0,0);
    }else if(ed.mode==KEYBOARD)draw_keyboard(l);
    else if(ed.mode==TEXT_TOOLS)draw_text(l);
    else draw_paint(l);
    if(ed.message){
        rect(20,75,600,32,0xff252535);label(28,79,0xffffffff,ed.message);
    }
    if(ed.prompt){
        const char *s=ed.prompt==SAVE_PROMPT?(ed.replacing?"Replace your saved graffiti?":"Save this graffiti?"):
            ed.prompt==CLEAR_PROMPT?"Erase all painted strokes?":"Start over?";
        rect(32,318,576,130,0xff009aff);label(55,336,0xff131313,s);
        bank_list(l,0x134,0,0);rect(ed.yes?234:341,392,64,31,0xff18d943);bank_list(l,0x13c,0,0);
    }
}
