#include "title_logo.h"
#include "float_bits.h"

/* The title uses rigid, owner-local JGC1 geometry. Each strip is a single
   opaque/cutout draw in the ordinary actor path. Pose the bank once, then
   submit only the strips touching each 2x resolve region, in source order. */
#define TITLE_MAX_BATCHES 48
typedef struct {float low[3],high[3];unsigned bone;} TitleBox;
typedef struct {int left,top,right,bottom;} TitleRect;
static TitleBox title_boxes[TITLE_MAX_BATCHES];
static const Chars *title_bank;

void chars_title_prepare(Chars *c)
{
    title_bank=NULL;
    if(c->vert_stride!=24 || c->h->n_chars!=4 || !c->h->n_batches ||
       c->h->n_batches>TITLE_MAX_BATCHES || c->h->n_bones>CHAR_RENDER_MAX_BONES)return;
    unsigned next_bone=0,next_batch=0;
    for(unsigned m=0;m<c->h->n_chars;m++){
        const JgcChar *ch=c->chars+m;
        if(!ch->nbones || ch->nbones>32 || ch->bone0!=next_bone ||
           ch->nbones>c->h->n_bones-next_bone || ch->nmotions!=1 || ch->motion0>=c->h->n_motions)return;
        for(unsigned i=0;i<ch->nbones;i++,next_bone++){
            const JgcBone *bone=c->bones+next_bone;
            if(bone->parent>=0 && ((unsigned)bone->parent<ch->bone0 || (unsigned)bone->parent>=next_bone))return;
            if(!bone->nbatch)continue;
            if(bone->batch0!=next_batch || bone->nbatch>c->h->n_batches-next_batch)return;
            for(unsigned j=0;j<bone->nbatch;j++,next_batch++){
                const JgcBatch *b=c->batch+next_batch;
                if((b->flags&~5u) || !b->n_vert || b->vert_off>c->h->n_verts ||
                   b->n_vert>c->h->n_verts-b->vert_off || (!(b->flags&4) && b->tex>=c->h->n_tex))return;
                const DrawVert *verts=(const DrawVert *)chars_batch_vertices(c,b);
                TitleBox *box=title_boxes+next_batch;box->bone=next_bone;
                for(unsigned axis=0;axis<3;axis++){
                    float lo=INFINITY,hi=-INFINITY;
                    for(unsigned v=0;v<b->n_vert;v++){
                        float position[3]={verts[v].x,verts[v].y,verts[v].z};
                        if(!isfinite(position[axis]))return;
                        if(position[axis]<lo)lo=position[axis];
                        if(position[axis]>hi)hi=position[axis];
                    }
                    box->low[axis]=lo;box->high[axis]=hi;
                }
            }
        }
    }
    if(next_batch==c->h->n_batches && next_bone==c->h->n_bones)title_bank=c;
}

/* Drop the same eight mantissa bits that the GE matrix commands discard.
   Camera and logo translations nearly cancel in this close-up. */
static float title_ge_float(float x){return jgr_float_from_bits(jgr_float_bits(x)&0xffffff00u);}
static void title_clip_rows(float out[3][4],const float projection[16],const float view[16])
{
    static const unsigned rows[3]={0,1,3};
    for(unsigned r=0;r<3;r++)for(unsigned j=0;j<4;j++){
        float v=0;for(unsigned k=0;k<4;k++)v+=title_ge_float(projection[4*rows[r]+k])*title_ge_float(view[k*4+j]);
        out[r][j]=v;
    }
}
static TitleRect title_project_box(const TitleBox *box,const float *matrix,const float camera[3][4])
{
    float box_clip[3][4];
    for(unsigned r=0;r<3;r++)for(unsigned j=0;j<4;j++){
        float v=j==3 ? camera[r][3]:0.f;
        for(unsigned k=0;k<3;k++)v+=camera[r][k]*title_ge_float(matrix[4*k+j]);
        box_clip[r][j]=v;
    }
    float left=INFINITY,top=INFINITY,right=-INFINITY,bottom=-INFINITY;
    for(unsigned corner=0;corner<8;corner++){
        float x=corner&1 ? box->high[0]:box->low[0],y=corner&2 ? box->high[1]:box->low[1],z=corner&4 ? box->high[2]:box->low[2];
        float clip[3];
        for(unsigned r=0;r<3;r++)clip[r]=box_clip[r][0]*x+box_clip[r][1]*y+box_clip[r][2]*z+box_clip[r][3];
        /* At the eye plane a projected box may cover the whole viewport. */
        if(!(clip[2]>.125f))return (TitleRect){0,0,SCR_W,SCR_H};
        float inv=1.f/clip[2],px=(1.f+clip[0]*inv)*(SCR_W*.5f),py=(1.f-clip[1]*inv)*(SCR_H*.5f);
        if(px<left)left=px;
        if(px>right)right=px;
        if(py<top)top=py;
        if(py>bottom)bottom=py;
    }
    /* Include raster subpixel rounding and float operation ordering at the
       edges. Integer output coordinates keep the original four sample sites. */
    if(right < -3.f || left > SCR_W+2.f || bottom < -3.f || top > SCR_H+2.f)return (TitleRect){0,0,0,0};
    return (TitleRect){(int)fmaxf(0,left-2.f),(int)fmaxf(0,top-2.f),
                       (int)fminf(SCR_W,right+3.f),(int)fminf(SCR_H,bottom+3.f)};
}
int chars_title_draw(Chars *c,const float root[16],const float projection[16],const float view[16],
                     float frame,int hold_first_three)
{
    if(title_bank!=c || gfx_title_tiles()<=1)return 0;
    for(unsigned m=0;m<4;m++){
        const JgcChar *ch=c->chars+m;
        int motion=hold_first_three && m<3 ? -1:(int)ch->motion0;
        chars_mesh_matrices(c,ch,motion,frame,root,posed_mats+ch->bone0);
    }
    float camera[3][4];title_clip_rows(camera,projection,view);
    TitleRect ranges[TITLE_MAX_BATCHES],all={SCR_W,SCR_H,0,0};
    for(unsigned b=0;b<c->h->n_batches;b++){
        const TitleBox *box=title_boxes+b;
        TitleRect rect=title_project_box(box,posed_mats[box->bone],camera);ranges[b]=rect;
        if(rect.left>=rect.right || rect.top>=rect.bottom)continue;
        if(rect.left<all.left)all.left=rect.left;
        if(rect.top<all.top)all.top=rect.top;
        if(rect.right>all.right)all.right=rect.right;
        if(rect.bottom>all.bottom)all.bottom=rect.bottom;
    }
    for(int y=all.top;y<all.bottom;y+=TITLE_TILE_HEIGHT)for(int x=all.left;x<all.right;x+=SCR_W/2){
        int end_x=x+SCR_W/2,end_y=y+TITLE_TILE_HEIGHT;
        TitleRect tile={end_x,end_y,x,y};
        for(unsigned b=0;b<c->h->n_batches;b++){
            TitleRect r=ranges[b];
            if(r.right<=x || r.bottom<=y || r.left>=end_x || r.top>=end_y)continue;
            if(r.left<tile.left)tile.left=r.left;
            if(r.top<tile.top)tile.top=r.top;
            if(r.right>tile.right)tile.right=r.right;
            if(r.bottom>tile.bottom)tile.bottom=r.bottom;
        }
        if(tile.left>=tile.right || tile.top>=tile.bottom)continue;
        if(tile.left<x)tile.left=x;
        if(tile.top<y)tile.top=y;
        if(tile.right>end_x)tile.right=end_x;
        if(tile.bottom>end_y)tile.bottom=end_y;
        int w=tile.right-tile.left,h=tile.bottom-tile.top;
        gfx_title_region_begin(tile.left,tile.top,w,h);
        state_begin();
        if(getenv_nocull)sceGuDisable(GU_CULL_FACE);
        int textured=-1,texture=-1;
        for(unsigned b=0;b<c->h->n_batches;b++){
            TitleRect r=ranges[b];
            if(r.right<=tile.left || r.bottom<=tile.top || r.left>=tile.right || r.top>=tile.bottom)continue;
            const JgcBatch *batch=c->batch+b;int use_texture=!(batch->flags&4);
            if(use_texture!=textured){
                if(use_texture)sceGuEnable(GU_TEXTURE_2D);else sceGuDisable(GU_TEXTURE_2D);
                textured=use_texture;
            }
            if(use_texture && texture!=batch->tex){bind_tex(c,batch->tex);texture=batch->tex;}
            gu_model(posed_mats[title_boxes[b].bone]);
            ge_submit_draw(GU_TRIANGLES,VFMT,batch->n_idx,chars_batch_indices(c,batch),chars_batch_vertices(c,batch));
            c->drawn_tris+=batch->n_idx/3;
        }
        state_end();gfx_title_region_end(tile.left,tile.top,w,h);
    }
    return 1;
}
