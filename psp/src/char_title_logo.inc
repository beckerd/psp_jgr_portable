#include "title_logo.h"
#include "float_bits.h"

/* The title uses rigid, owner-local JGC1 geometry. Each strip is a single
   opaque/cutout draw in the ordinary actor path. Pose the bank once, then
   submit only the strips touching each 2x resolve region, in source order. */
#define TITLE_MAX_BATCHES 48
typedef struct {float low[3],high[3];unsigned bone;} TitleBox;
typedef struct {int left,top,right,bottom;} TitleRect;
static TitleBox title_boxes[TITLE_MAX_BATCHES];
enum { TITLE_BONES=64, TITLE_TILE_COLS=3, TITLE_TILES=12, TITLE_INDEX_WORDS=16384, TITLE_CACHE_VERTICES=512 };
typedef struct {unsigned short offset,count;} TitleRun;
typedef struct {TitleRun tiles[TITLE_TILES];TitleRect bounds;int ready;} TitleCoverage;
static TitleCoverage title_coverage[TITLE_MAX_BATCHES];
static unsigned short *title_indices;
static unsigned title_words;
static int title_origin_x,title_origin_y;
static float title_bind[TITLE_BONES][16] __attribute__((aligned(16)));
static float title_root[16],title_camera[3][4];
static int title_key_valid;
static const Chars *title_bank;

static void title_forget(const Chars *bank)
{
    if(title_bank!=bank)return;
    free(title_indices);title_indices=NULL;title_bank=NULL;title_key_valid=0;
}

static void title_prepare_bank(Chars *c)
{
    if(title_bank){gfx_wait_idle();title_forget(title_bank);}
    if(c->vert_stride!=24 || c->h->n_chars!=4 || !c->h->n_batches ||
       c->h->n_batches>TITLE_MAX_BATCHES || c->h->n_bones>TITLE_BONES)return;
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
                   b->n_vert>c->h->n_verts-b->vert_off || b->idx_off>c->h->n_idx ||
                   b->n_idx>c->h->n_idx-b->idx_off || (b->n_idx%3) || (!(b->flags&4) && b->tex>=c->h->n_tex))return;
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
    if(next_batch==c->h->n_batches && next_bone==c->h->n_bones){
        title_bank=c;title_indices=memalign(64,TITLE_INDEX_WORDS*sizeof *title_indices);
    }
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
/* Once the first three models settle, their geometry and the logo camera
   stay fixed over a moving scene. Bin their original triangle indices by
   tile during title-bank loading. Each list keeps the source
   order. The GE still draws and resolves the logo against this frame's scene. */
static void title_cache_batch(Chars *c,unsigned b,const float camera[3][4])
{
    const JgcBatch *batch=c->batch+b;
    if(batch->n_vert>TITLE_CACHE_VERTICES || batch->n_idx%3 || batch->n_idx>1536)return;
    const float *matrix=title_bind[title_boxes[b].bone];
    const DrawVert *verts=(const DrawVert *)chars_batch_vertices(c,batch);
    const unsigned short *idx=chars_batch_indices(c,batch);
    for(unsigned j=0;j<batch->n_idx;j++)if(idx[j]>=batch->n_vert)return;
    typedef struct {unsigned short left,right,top,bottom;} TileSides;
    unsigned short masks[512];TileSides sides[TITLE_CACHE_VERTICES];
    for(unsigned i=0;i<batch->n_vert;i++){
        float position[4]={verts[i].x,verts[i].y,verts[i].z,1},world[4]={0,0,0,1},clip[3]={0};
        for(unsigned r=0;r<3;r++)for(unsigned k=0;k<4;k++)world[r]+=title_ge_float(matrix[4*r+k])*position[k];
        for(unsigned r=0;r<3;r++)for(unsigned k=0;k<4;k++)clip[r]+=camera[r][k]*world[k];
        if(!(clip[2]>.125f))return;
        float inv=1.f/clip[2];
        float px=(1.f+clip[0]*inv)*(SCR_W*.5f),py=(1.f-clip[1]*inv)*(SCR_H*.5f);
        if(!isfinite(px) || !isfinite(py))return;
        TileSides side={0};
        for(unsigned col=0;col<TITLE_TILE_COLS;col++){
            int left=title_origin_x+(int)col*TITLE_TILE_WIDTH,right=left+TITLE_TILE_WIDTH;
            unsigned column=0x249u<<col; /* this column in all four rows */
            if(px+3.f>left && px+3.f>0)side.left|=column;
            if(px-3.f<right && px-3.f<SCR_W)side.right|=column;
        }
        for(unsigned row=0;row<TITLE_TILES/TITLE_TILE_COLS;row++){
            int top=title_origin_y+(int)row*TITLE_TILE_HEIGHT,bottom=top+TITLE_TILE_HEIGHT;
            unsigned band=7u<<(TITLE_TILE_COLS*row);
            if(py+3.f>top && py+3.f>0)side.top|=band;
            if(py-3.f<bottom && py-3.f<SCR_H)side.bottom|=band;
        }
        sides[i]=side;
    }
    /* A face can reach a tile only if at least one of its vertices is on
       the admitted side of each boundary. Include three pixels for the
       GE's matrix and subpixel rounding. */
    unsigned counts[TITLE_TILES]={0},words=0;
    for(unsigned j=0;j<batch->n_idx;j+=3){
        TileSides a=sides[idx[j]],d=sides[idx[j+1]],e=sides[idx[j+2]];
        unsigned mask=(a.left|d.left|e.left)&(a.right|d.right|e.right)&
                      (a.top|d.top|e.top)&(a.bottom|d.bottom|e.bottom);
        masks[j/3]=mask;
        for(;mask;mask&=mask-1){counts[__builtin_ctz(mask)]+=3;words+=3;}
    }
    if(words>TITLE_INDEX_WORDS-title_words)return;
    unsigned next[TITLE_TILES];
    for(unsigned t=0;t<TITLE_TILES;t++){
        next[t]=title_words;title_coverage[b].tiles[t]=(TitleRun){title_words,counts[t]};
        title_words+=counts[t];
    }
    for(unsigned j=0;j<batch->n_idx;j+=3){
        for(unsigned mask=masks[j/3];mask;mask&=mask-1){
            unsigned t=(unsigned)__builtin_ctz(mask);
            memcpy(title_indices+next[t],idx+j,3*sizeof *idx);next[t]+=3;
        }
    }
    title_coverage[b].ready=1;
}
void chars_title_prepare(Chars *c,const float root[16],const float projection[16],const float view[16])
{
    title_prepare_bank(c);
    if(title_bank!=c || !title_indices)return;
    title_words=0;memset(title_coverage,0,sizeof title_coverage);
    title_clip_rows(title_camera,projection,view);memcpy(title_root,root,sizeof title_root);
    for(unsigned m=0;m<4;m++){
        const JgcChar *ch=c->chars+m;chars_mesh_matrices(c,ch,-1,0,root,title_bind+ch->bone0);
    }
    int left=SCR_W,top=SCR_H;
    for(unsigned b=0;b<c->h->n_batches;b++){
        const TitleBox *box=title_boxes+b;TitleRect r=title_project_box(box,title_bind[box->bone],title_camera);
        title_coverage[b].bounds=r;
        if(r.left<r.right && r.top<r.bottom){
            if(r.left<left)left=r.left;
            if(r.top<top)top=r.top;
        }
    }
    title_origin_x=left%TITLE_TILE_WIDTH;title_origin_y=top%TITLE_TILE_HEIGHT;
    if(title_origin_x)title_origin_x-=TITLE_TILE_WIDTH;
    if(title_origin_y)title_origin_y-=TITLE_TILE_HEIGHT;
    for(unsigned b=0;b<c->h->n_batches;b++)title_cache_batch(c,b,title_camera);
#ifdef __PSP__
    if(title_words)sceKernelDcacheWritebackRange(title_indices,title_words*sizeof *title_indices);
#endif
    title_key_valid=1;
}
int chars_title_draw(Chars *c,const float root[16],const float projection[16],const float view[16],
                     float frame,int hold_first_three)
{
    if(title_bank!=c || gfx_title_tiles()<=1)return 0;
    float camera[3][4];title_clip_rows(camera,projection,view);
    int fixed=hold_first_three && title_key_valid && !memcmp(title_root,root,sizeof title_root) && !memcmp(title_camera,camera,sizeof title_camera);
    for(unsigned m=0;m<4;m++){
        if(fixed && m<3)continue;
        const JgcChar *ch=c->chars+m;int motion=hold_first_three && m<3 ? -1:(int)ch->motion0;
        chars_mesh_matrices(c,ch,motion,frame,root,posed_mats+ch->bone0);
    }
    TitleRect ranges[TITLE_MAX_BATCHES],all={SCR_W,SCR_H,0,0};
    for(unsigned b=0;b<c->h->n_batches;b++){
        const TitleBox *box=title_boxes+b;
        const float *matrix=fixed && box->bone<c->chars[3].bone0 ? title_bind[box->bone]:posed_mats[box->bone];
        TitleRect rect=fixed && box->bone<c->chars[3].bone0 ? title_coverage[b].bounds:title_project_box(box,matrix,camera);ranges[b]=rect;
        if(rect.left>=rect.right || rect.top>=rect.bottom)continue;
        if(rect.left<all.left)all.left=rect.left;
        if(rect.top<all.top)all.top=rect.top;
        if(rect.right>all.right)all.right=rect.right;
        if(rect.bottom>all.bottom)all.bottom=rect.bottom;
    }
    int width=fixed ? TITLE_TILE_WIDTH:SCR_W/2;
    for(int y=fixed ? title_origin_y:all.top;y<all.bottom;y+=TITLE_TILE_HEIGHT)for(int x=fixed ? title_origin_x:all.left;x<all.right;x+=width){
        int end_x=x+width,end_y=y+TITLE_TILE_HEIGHT;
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
        state_begin(0);
        if(getenv_nocull)sceGuDisable(GU_CULL_FACE);
        int textured=-1,texture=-1;
        for(unsigned b=0;b<c->h->n_batches;b++){
            TitleRect r=ranges[b];
            if(r.right<=tile.left || r.bottom<=tile.top || r.left>=tile.right || r.top>=tile.bottom)continue;
            const JgcBatch *batch=c->batch+b;int use_texture=!(batch->flags&4);
            unsigned bone=title_boxes[b].bone;
            const float *matrix=fixed && bone<c->chars[3].bone0 ? title_bind[bone]:posed_mats[bone];
            const unsigned short *indices=chars_batch_indices(c,batch);unsigned count=batch->n_idx;
            if(fixed && title_coverage[b].ready && (bone<c->chars[3].bone0 || !memcmp(matrix,title_bind[bone],12*sizeof(float)))){
                TitleRun run=title_coverage[b].tiles[TITLE_TILE_COLS*((y-title_origin_y)/TITLE_TILE_HEIGHT)+(x-title_origin_x)/width];
                if(!run.count)continue;
                indices=title_indices+run.offset;count=run.count;
            }
            if(use_texture!=textured){
                if(use_texture)sceGuEnable(GU_TEXTURE_2D);else sceGuDisable(GU_TEXTURE_2D);
                textured=use_texture;
            }
            if(use_texture && texture!=batch->tex){bind_tex(c,batch->tex);texture=batch->tex;}
            gu_model(matrix);
            ge_submit_draw(GU_TRIANGLES,VFMT,count,indices,chars_batch_vertices(c,batch));
            c->drawn_tris+=count/3;
        }
        state_end();gfx_title_region_end(tile.left,tile.top,w,h);
    }
    return 1;
}
