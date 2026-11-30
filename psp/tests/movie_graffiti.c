/* Actual movie/ending preflight, loader and draw-body regression.
 * Only unrelated rendering/audio services are recording host adapters. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Player's unrelated HUD pointer tables have a 32-bit target ABI. */
#define JGR_SOURCE_DATA_PTR_HUD_TEXT_INC
#define JGR_SOURCE_DATA_PTR_TRICK_HUD_TABLES_INC
static char HUD_DIGITS[11][3],TRICK_SUFFIX[16];
static const char *HUD_NOTICE_TEXT[2],*TRICK_NAMES[7][30];
static int TRICK_POINTS[20],TRICK_BONUS[16];
static unsigned char TRICK_GRIND_IDS[16][2][6],TRICK_AIR_IDS[16][2][4];
#include "endingplay.h"
#include "movie_assets_check.h"
#include "charpose.h"
#include "movie_shadow.h"
#include "garage_shadow_stream.h"
#include "ge_projection.h"
#include "gfx.h"
#include "font.h"
#include "audio.h"
#include "graffiti_jpeg.h"
/* Movie playback reads prepared gallery selections; only the garage imports JPEGs. */
int graffiti_jpeg_read(const char *f,unsigned size,unsigned short *p,unsigned char *d)
{(void)f;(void)size;(void)p;(void)d;return -1;}
static CharPose movie_pose[CHAR_RENDER_MAX_BONES];
static unsigned movie_render_us[4],binds[3],draws,clipped_draws,flushes,quads;
static unsigned last_cel_draw,last_blended_draw;
static unsigned int cel_colour[2];
static const unsigned short *selected_pixels[3];
static unsigned selected_bytes[3];
static unsigned short *bound_pixels;static unsigned bound_width,bound_height;
void audio_free_movie_voice(void){}
void sceKernelDcacheWritebackRange(const void *p,unsigned n)
{assert(p&&n);flushes++;}
int chars_load(Chars *c,const char *path)
{
    memset(c,0,sizeof *c);FILE *f=fopen(path,"rb");if(!f)return -1;
    fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);c->base=malloc(n);
    assert(c->base&&fread(c->base,1,n,f)==(size_t)n);fclose(f);c->h=(void *)c->base;
    assert(!memcmp(c->h->magic,"JGC3",4));
    c->chars=(void *)(c->base+c->h->off_chars);c->bones=(void *)(c->base+c->h->off_bones);
    c->batch=(void *)(c->base+c->h->off_batches);c->motions=(void *)(c->base+c->h->off_motions);
    c->verts=c->base+c->h->off_verts;c->vert_stride=40;return 0;
}
void chars_free(Chars *c){free(c->base);memset(c,0,sizeof *c);}
#include "movie_material_runtime.inc"
static unsigned movie_prepare_lighting(const Movie *m,Chars *c)
{
    (void)m;(void)c;
#ifdef CHECK_MOVIE_MATERIALS
    size_t bytes=c->h->n_verts*40u;
    unsigned char *expected=malloc(bytes);assert(expected);memcpy(expected,c->verts,bytes);
    unsigned short *flags=malloc(c->h->n_batches*sizeof *flags);assert(flags);
    for(unsigned i=0;i<c->h->n_batches;i++) {
        const JgcBatch *b=c->batch+i;
        flags[i]=b->flags;
        if((b->flags&17u)==17 && ((b->flags>>5)&7)==4 && ((b->flags>>8)&7)==6)
            flags[i]=(flags[i]&~(7u<<8))|(1u<<8);
        if((b->flags>>12&3)!=1 || (b->flags&4))continue;
        for(unsigned j=0;j<b->n_vert;j++) {
            unsigned char *v=expected+(b->vert_off+j)*40;
            if(v[26]&1){memset(v+8,255,3);flags[i]&=~8u;}
        }
    }
    chars_prepare_movie_materials(c);assert(!memcmp(c->verts,expected,bytes));free(expected);
    for(unsigned i=0;i<c->h->n_batches;i++)assert(c->batch[i].flags==flags[i]);
    free(flags);
#endif
    return 0;
}
void chars_scene_lighting(const CharLight *a,const CharLight *b)
{if(b){assert(a && a->raw_direction);memcpy(cel_colour,b->color,sizeof cel_colour);}}
void chars_world_frustum(const float p[6][4]){(void)p;}
void chars_batch_frustum(const float p[6][4]){(void)p;}
void chars_external_texture(const unsigned short *pixels,unsigned width,unsigned height)
{
    bound_pixels=(unsigned short *)pixels;bound_width=width;bound_height=height;
    if(!pixels){assert(!width&&!height);return;}
    unsigned slot=3;for(unsigned i=0;i<3;i++)if(pixels==selected_pixels[i])slot=i;
    assert(slot<3&&width==(slot?256u:128u)&&height==128&&width*height*2==selected_bytes[slot]);
    /* Read the last submitted texel under ASan: width mismatches cannot
       silently bind a larger GE image than the allocated normalized image. */
    volatile unsigned last=pixels[width*height-1];(void)last;binds[slot]++;
}
static void draw_model(void){draws++;if(bound_pixels)assert(bound_width*bound_height);}
void chars_draw_movie_actor(Chars *c,int model,const float *root,const CharPose *p,const float guard[6][4])
{(void)c;(void)model;(void)root;(void)p;assert(guard);draw_model();last_cel_draw=draws;}
static int street_movie;
void chars_draw_material_pose_clipped(Chars *c,int model,const float *root,const CharPose *p,int pass,const float planes[6][4])
{
    if(street_movie) {
        unsigned sign_slot=street_movie==2 ? 83:82,truck_slot=street_movie==2 ? 19:18;
        assert(c->blend_depth_texture==(model==18 ? sign_slot:model==19 ? truck_slot:0));
    }
    (void)root;(void)p;assert(planes);clipped_draws++;draw_model();if(pass)last_blended_draw=draws;
}
void chars_draw_material_pass(Chars *c,int model,const float *root,const CharPose *p,int motion,float frame,float alpha,const unsigned short *map,int pass)
{(void)c;(void)model;(void)root;(void)p;(void)motion;(void)frame;(void)alpha;(void)map;(void)pass;draw_model();}
void player_camera_matrix(const float *p,const float *f,int32_t r,float *m)
{(void)p;(void)f;(void)r;for(unsigned i=0;i<16;i++)m[i]=i%5==0;}
float player_camera_focal(int32_t angle,float width,float scale){(void)angle;return width*scale;}
/* Keep the optional older preflight comparison buildable. Current playback
   runs the actual chunk worker and defers source retirement across teardown. */
#ifdef JGR_MOVIE_GRAFFITI_LEGACY_SHADOW
void garage_shadow_begin(void){}
void garage_shadow_submit(void *p,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{(void)p;(void)v;(void)nv;(void)ix;(void)ni;}
void garage_shadow_end(const float view[16]){(void)view;}
int movie_shadow_actor(const Movie *m,const Chars *c,unsigned actor,const float view[16],GarageShadowSubmit submit,void *context)
{(void)m;(void)c;(void)actor;(void)view;(void)submit;(void)context;return 0;}
static void shadow_finish(void){}
#else
static GarageShadowStep shadow_step;
static void *shadow_job,*release_arg;
static void (*shadow_release)(void *);
static unsigned shadow_meshes,shadow_retirements,hidden_frames;
int me_shadow_available(void){return 1;}
static void shadow_capture(void *ctx,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    (void)ctx;assert(nv && nv<=64 && ni && ni<=3072 && ni%3==0);
    for(unsigned i=0;i<nv;i++)for(unsigned c=0;c<3;c++)assert(isfinite(v[i][c]));
    for(unsigned i=0;i<ni;i++)assert(ix[i]<nv);
    shadow_meshes++;
}
static void shadow_finish(void)
{
    if(!shadow_step)return;
    int done=0;
    for(unsigned i=0;!done;i++){assert(i<10000);done=shadow_step(shadow_job,shadow_capture,NULL);}
    assert(done==1);shadow_step=NULL;
    if(shadow_release){shadow_release(release_arg);shadow_release=NULL;shadow_retirements++;}
}
int garage_shadow_stream_frame(const void *owner,unsigned tag,const float view[16],int visible)
{assert(owner && tag && view);hidden_frames+=!visible;shadow_finish();return 1;}
int garage_shadow_stream_submit(void *job,unsigned bytes,GarageShadowStep step)
{
    assert(!shadow_step && job && !((uintptr_t)job&63) && bytes && !(bytes&63));
    shadow_job=job;shadow_step=step;
    assert(!step(job,shadow_capture,NULL));return 1;
}
int garage_shadow_stream_retire(const void *owner,void (*release)(void *),void *arg)
{
    assert(owner);if(!shadow_step)return 0;
    assert(!shadow_release);shadow_release=release;release_arg=arg;return 1;
}
#endif
void gfx_mode2d(void){}
void gfx_quad(float x,float y,float w,float h,unsigned colour){(void)x;(void)y;(void)w;(void)h;(void)colour;quads++;}
void font_real_draw_xy(float x,float y,float sx,float sy,unsigned colour,const char *s)
{(void)x;(void)y;(void)sx;(void)sy;(void)colour;(void)s;}
#include "movie_graffiti_runtime.inc"
extern int source_data_ptr_movie_tables_load(void);
static void verify_pixels(EndingPlay *e,const unsigned char *save)
{
    for(unsigned size=0;size<3;size++) {
        selected_pixels[size]=e->graffiti[size];selected_bytes[size]=0;
        if(!e->graffiti[size])continue;
        if(save[0x3e5+size]==GRAFFITI_EDITOR_ID){
            selected_bytes[size]=graffiti_texture_bytes(size);
            for(unsigned j=0;j<graffiti_texture_pixels(size);j++)
                assert(e->graffiti[size][j]==(unsigned short)(0xf004+size));
            continue;
        }
        char path[64];snprintf(path,sizeof path,"grf/%c%02u.bin","sml"[size],save[0x3e5+size]);
        FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
        assert(bytes==(long)(size?65536:32768));selected_bytes[size]=(unsigned)bytes;
        for(unsigned i=0;i<(unsigned)bytes/2;i++) {
            unsigned char pixel[2];assert(fread(pixel,1,2,f)==2);
            unsigned a=pixel[0]|pixel[1]<<8;
            /* Independent channel expression for ARGB4444 -> ABGR4444. */
            unsigned expected=(a&0xf000)|((a&0x000f)<<8)|(a&0x00f0)|((a&0x0f00)>>8);
            assert(e->graffiti[size][i]==expected);
        }
        assert(fgetc(f)==EOF);fclose(f);
    }
}
static void playback(int id,int ending,const unsigned char *save)
{
    EndingPlay e={0};e.single_movie=ending?0:id+1;
    street_movie=(id==2 || id==3) ? id:0;
    int ok=load_movie(&e,id,save);assert(ok&&!e.load_step&&!e.load_error);
    assert(e.actors.blend_depth_texture==((id==5 || id==7)?41u:0u));
    unsigned siding_batches=0;
    unsigned cuff_core=0,cuff_shell=0,eyes=0,studio_reflection=0;
    for(unsigned i=0;i<e.actors.h->n_batches;i++) {
        const JgcBatch *b=e.actors.batch+i;
        if(id==27)assert(b->tex!=67);
        if(id==28) {
            assert(b->tex!=167 && b->tex!=192);
            if(b->tex==191) {
                assert((b->flags&2) && !(b->flags&2048));
                if(b->flags&4)cuff_core+=b->n_idx/3;
                else cuff_shell+=b->n_idx/3;
            }
            if(b->tex==5 && (b->flags&4))eyes+=b->n_idx/3;
            if(b->tex==5 && (b->flags&2048))studio_reflection++;
        }
        if((b->flags&1) && b->tex+1u==e.actors.blend_depth_texture)siding_batches++;
    }
    assert(siding_batches==((id==5 || id==7)?4u:0u));
    if(id==20) {
        const JgcBatch *badge=e.actors.batch+537;
        assert(badge[0].tex==54 && (badge[0].flags&1));
        assert(badge[1].tex==55 && !(badge[1].flags&1));
        assert((badge[2].flags&5)==4);
    }
    if(id==28)assert(cuff_core==662 && cuff_shell==662 && eyes==4 && studio_reflection==1);
    verify_pixels(&e,save);
    unsigned visited=0;
    /* Exercise the actual draw function for every source segment, including
       normalized S/M/L bindings even when movie33 itself does not use one. */
    for(unsigned frame=0;frame<200000&&!e.movie.done&&!e.movie.error;frame++) {
        movie_step(&e.movie,1);
        if(e.movie.phase==14 && e.movie.fade==1.f) {
            unsigned before=draws,sprites=quads;endingplay_draw_movie(&e);assert(!e.error && draws==before && quads==sprites);
        }
        if(e.movie.phase>=14 && e.movie.fade<1.f && !(visited&(1u<<e.movie.segment))) {
            unsigned prior_clipped=clipped_draws;
            unsigned prior_draws=draws;
            endingplay_draw_movie(&e);assert(!e.error);visited|=1u<<e.movie.segment;
            if(street_movie)assert(!e.actors.blend_depth_texture);
            if(((id==8 || id==10) && e.movie.segment==5) ||
               ((id==16 || id==18) && e.movie.segment==3))
                assert(last_cel_draw>prior_draws && last_blended_draw>last_cel_draw);
            const Scene *source=&e.movie.source;
            uint32_t lights=scene_word(source,e.movie.descriptor+4);
            uint32_t cel=scene_word(source,lights+4);
            assert(cel_colour[1]==scene_word(source,cel+20));
            assert(cel_colour[0]==scene_word(source,cel+24));
            /* Both Benten routes have scenery in every shot, including
               the studio desk and speakers on either side of the canal. */
            if(id==12 || id==13)assert(clipped_draws>prior_clipped);
        }
    }
    assert(e.movie.done&&!e.movie.error&&visited==((1u<<e.movie.count)-1));release_movie(&e);
    shadow_finish(); /* Source may outlive its movie/actor owners. */
}
int main(int argc,char **argv)
{
    assert(argc>=2);assert(!source_data_ptr_movie_tables_load());unsigned char save[1024]={0};char missing[64];
    if(!strcmp(argv[1],"ending_preflight")) {
        assert(argc==3);int expected=atoi(argv[2]);
        int ending=ending_assets_available(save,0,missing);printf("ending=%d missing=%s\n",ending,missing);
        assert(ending==expected);return 0;
    }
    if(!strcmp(argv[1],"preflight")) {
        assert(argc==4);int index=atoi(argv[2]),expected=atoi(argv[3]);
        for(unsigned i=0;i<3;i++)save[0x3e5+i]=(unsigned char)index;
        int movie=movie_assets_available(33,save,missing);printf("movie33=%d missing=%s\n",movie,missing);assert(movie==expected);
        int ending=ending_assets_available(save,0,missing);printf("ending=%d missing=%s\n",ending,missing);assert(ending==expected);return 0;
    }
    if(!strcmp(argv[1],"load_failure")) {
        assert(argc==3);for(unsigned i=0;i<3;i++)save[0x3e5+i]=(unsigned char)atoi(argv[2]);
        /* Movie2 uses S/M/L; ending25 uses only M. A malformed unused
           L must not make the loader read an unreferenced texture. */
        for(unsigned route=0;route<2;route++) {
            EndingPlay e={0};int id=route?25:2;e.single_movie=route?0:id+1;
            int ok=load_movie(&e,id,save);
            if(!route || save[0x3e5]>=34)assert(!ok&&e.load_step==3&&e.load_error<0);
            else {assert(ok);verify_pixels(&e,save);}
            release_movie(&e);
        }
        puts("Malformed selected graffiti rejected by real movie/ending loader");return 0;
    }
    if(!strcmp(argv[1],"custom")){
        for(unsigned i=0;i<3;i++){
            unsigned count=graffiti_texture_pixels(i);
            unsigned short *p=malloc(count*2);assert(p);
            for(unsigned j=0;j<count;j++)p[j]=0xf004+i;
            assert(graffiti_art_save(i,"TEST",p)==GRAFFITI_EDITOR_ID);
            free(p);save[0x3e5+i]=GRAFFITI_EDITOR_ID;
        }
        assert(movie_assets_available(2,save,missing));
        assert(ending_assets_available(save,0,missing));
        playback(2,0,save);playback(25,1,save);
        assert(binds[0]&&binds[1]&&binds[2]);
        return 0;
    }
    assert(!strcmp(argv[1],"all"));
    for(unsigned index=0;index<34;index++) {
        for(unsigned i=0;i<3;i++)save[0x3e5+i]=(unsigned char)index;
        assert(movie_assets_available(33,save,missing));assert(ending_assets_available(save,0,missing));
    }
    memset(save,0,sizeof save);
    for(int id=0;id<35;id++)playback(id,0,save);
    playback(25,1,save);playback(26,1,save);
#ifndef JGR_MOVIE_GRAFFITI_LEGACY_SHADOW
    assert(shadow_meshes && shadow_retirements);
#endif
    assert(binds[0]&&binds[1]&&binds[2]&&draws&&flushes);
    printf("Movie graffiti checks passed: 34 selected sets, 35 movie routes, 2 ending routes, bindings=%u/%u/%u draws=%u\n",binds[0],binds[1],binds[2],draws);return 0;
}
