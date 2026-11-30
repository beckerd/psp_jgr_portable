/* Keep the editable paint and text separate. Erasing or moving letters only
   rebuilds the affected layer. GU uploads and save files use the same pixels. */
static unsigned short over_pixel(unsigned short foreground,unsigned short background)
{
    int a=foreground>>12,b=background>>12;
    if(!a)return background;
    if(a==15 || !b)return foreground;
    int back=b*(15-a),alpha=a*15+back;
    unsigned short result=(unsigned short)(((alpha+7)/15)<<12);
    for(int shift=0;shift<12;shift+=4){
        int f=(foreground>>shift)&15,g=(background>>shift)&15;
        result|=((f*a*15+g*back+alpha/2)/alpha)<<shift;
    }
    return result;
}
static void paint_line(float ax,float ay,float bx,float by,int radius)
{
    /* XL is twice as wide on the in-game wall as it is in PSP texture RAM. */
    float stretch=ed.size==2?2.f:1.f;
    float dx=(bx-ax)*stretch,dy=by-ay,length=dx*dx+dy*dy;
    int x0=clampi(floorf(fminf(ax,bx)-radius/stretch),0,ed.width-1);
    int x1=clampi(ceilf(fmaxf(ax,bx)+radius/stretch),0,ed.width-1);
    int y0=clampi(floorf(fminf(ay,by)-radius),0,127);
    int y1=clampi(ceilf(fmaxf(ay,by)+radius),0,127);
    for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
        float xx=(x-ax)*stretch,yy=y-ay,k=length?clampf((xx*dx+yy*dy)/length,0.f,1.f):0;
        xx-=k*dx;yy-=k*dy;
        float distance=sqrtf(xx*xx+yy*yy);
        if(distance>=radius+.5f)continue;
        unsigned short *dst=ed.paint+y*ed.width+x;
        int coverage=clampi((int)((radius+.5f-distance)*15.f+.5f),0,15);
        if(ed.paint_tool==ERASER){
            int remaining=((*dst>>12)*(15-coverage)+7)/15;
            *dst=remaining?(unsigned short)((*dst&0xfff)|(remaining<<12)):0;
        }else *dst=over_pixel((ed.rgb&0xfff)|(coverage<<12),*dst);
    }
    ed.dirty_art=1;
}
static int letter_mask(int index)
{
    Letter *letter=ed.word.letters+index;
    int key=(letter->japanese<<16)|(letter->member<<8)|letter->shape;
    if(ed.mask_key[index]==key)return 1;
    unsigned char *mask=ed.masks+index*GLYPH_SIDE*GLYPH_SIDE;
    if(graffiti_glyph_mask(letter->japanese,letter->member,letter->shape,mask))return 0;
    ed.mask_key[index]=key;return 1;
}
static int mask_sample(const unsigned char *m,float u,float v)
{
    if(u<0.f || v<0.f || u>=63.f || v>=63.f)return 0;
    int x=(int)u,y=(int)v;
    float fx=u-x,fy=v-y;m+=y*64+x;
    return (int)((1.f-fy)*((1.f-fx)*m[0]+fx*m[1])+fy*((1.f-fx)*m[64]+fx*m[65])+.5f);
}
typedef struct { float x,y,z; } EditorPoint;
typedef struct { float cp,sp,cy,sy,cr,sr; } EditorRotation;
static EditorRotation angles(float pitch,float yaw,float roll)
{
    return (EditorRotation){cosf(pitch),sinf(pitch),cosf(yaw),sinf(yaw),cosf(roll),sinf(roll)};
}
static EditorPoint rotate_point(EditorPoint p,EditorRotation r)
{
    float y=p.y*r.cp-p.z*r.sp,z=p.y*r.sp+p.z*r.cp;
    float x=p.x*r.cy+z*r.sy;
    return (EditorPoint){x*r.cr-y*r.sr,x*r.sr+y*r.cr,z*r.cy-p.x*r.sy};
}
static void stamp_letter(int index)
{
    const Letter *letter=ed.word.letters+index;
    const unsigned char *mask=ed.masks+index*GLYPH_SIDE*GLYPH_SIDE;
    float real_width=128<<ed.size,pixel_width=real_width/ed.width;
    float advance=fminf(106.f,(real_width-10.f)/ed.word.count);
    EditorRotation group=angles(ed.word.pitch,ed.word.yaw,ed.word.angle);
    EditorRotation local=angles(letter->pitch,letter->yaw,letter->angle);
    EditorPoint center=rotate_point((EditorPoint){
        (index-(ed.word.count-1)*.5f)*advance+letter->x,letter->y,letter->z},group);
    EditorPoint right=rotate_point(rotate_point((EditorPoint){1,0,0},local),group);
    EditorPoint down=rotate_point(rotate_point((EditorPoint){0,1,0},local),group);
    const float focus=1024.f;
    float sx=letter->sx*advance/64.f,sy=letter->sy*advance/64.f;
    float xmin=ed.width,xmax=-1,ymin=128,ymax=-1;
    for(int corner=0;corner<4;corner++){
        float y=(corner&2)?32.f:-32.f;
        float x=((corner&1)?32.f:-32.f)*sx*(1.f+letter->lens*y/32.f);
        y*=sy;
        float depth=focus-center.z-x*right.z-y*down.z;
        if(depth<1.f){xmin=ymin=0;xmax=ed.width-1;ymax=127;break;}
        float px=(real_width*.5f+(center.x+right.x*x+down.x*y)*focus/depth)/pixel_width;
        float py=64.f+(center.y+right.y*x+down.y*y)*focus/depth;
        xmin=fminf(xmin,px);xmax=fmaxf(xmax,px);ymin=fminf(ymin,py);ymax=fmaxf(ymax,py);
    }
    int x0=clampi(floorf(xmin),0,ed.width-1),x1=clampi(ceilf(xmax),0,ed.width-1);
    int y0=clampi(floorf(ymin),0,127),y1=clampi(ceilf(ymax),0,127);
    const Tex2d *atlas=&ed.textures->t[4+letter->pattern/64];
    int tile=letter->pattern%64,tx=(tile%8)*64,ty=(tile/8)*64;
    for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
        /* Inverse project this canvas pixel onto the transformed letter.
           The denominator is affine in x/y so even a tilted letter has the
           same perspective shape in its saved art and in the editor. */
        float dx=(x+.5f)*pixel_width-real_width*.5f,dy=y+.5f-64.f;
        float a00=focus*right.x+dx*right.z,a01=focus*down.x+dx*down.z;
        float a10=focus*right.y+dy*right.z,a11=focus*down.y+dy*down.z;
        float det=a00*a11-a10*a01;
        if(fabsf(det)<1.e-4f)continue;
        float bx=dx*(focus-center.z)-focus*center.x,by=dy*(focus-center.z)-focus*center.y;
        float vy=(a00*by-a10*bx)/(det*sy);
        float perspective=1.f+letter->lens*vy/32.f;
        if(perspective<.25f)continue;
        float u=(a11*bx-a01*by)/(det*sx*perspective)+31.5f,v=vy+31.5f;
        int a=mask_sample(mask,u,v);if(!a)continue;
        int pattern_x=clampi((int)u,0,63),pattern_y=clampi((int)v,0,63);
        unsigned short color=atlas->px[(ty+pattern_y)*atlas->w+tx+pattern_x];
        color=(color&0xfff)|(((a*(color>>12)+127)/255)<<12);
        unsigned short *dst=ed.text+y*ed.width+x;
        *dst=over_pixel(color,*dst);
    }
}
static int compose_canvas(void)
{
    if(!ed.canvas || !ed.textures || ed.textures->n<6)return 0;
    if(ed.dirty_text){
        for(int i=0;i<ed.word.count;i++)if(!letter_mask(i)){
            ed.message="Could not read the graffiti letter artwork.";return 0;
        }
        memset(ed.text,0,ed.width*128*sizeof *ed.text);
        for(int i=0;i<ed.word.count;i++)stamp_letter(i);
        ed.dirty_text=0;ed.dirty_art=1;
    }
    if(ed.dirty_art){
        for(int i=0;i<ed.width*128;i++)
            ed.canvas[i]=ed.over?over_pixel(ed.paint[i],ed.text[i]):over_pixel(ed.text[i],ed.paint[i]);
        sceKernelDcacheWritebackRange(ed.canvas,ed.width*128*sizeof *ed.canvas);
        ed.dirty_art=0;
    }
    return 1;
}
