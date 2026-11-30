#include "graffiti_library.h"
#include "graffiti_jpeg.h"
#include "graffiti_texture_size.h"
#include "asset_progress.h"
#include "portable_crc32.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef __PSP__
#include <pspkernel.h>
#if JGR_PORTABLE_ASSETS
#include "portable_assets.h"
#endif
#endif

/* The asset fopen wrapper still handles built-ins. Only paths constructed
   below the save root use libc directly; imported names must be a basename. */
enum { PATH_CAP=768, PICTURE_COUNT=GRAFFITI_LAST_ID-GRAFFITI_FIRST_PICTURE+1, PHOTO_NAME=256 };
typedef struct {
    char magic[4];
    uint32_t crc;
    unsigned char size,id,erase,reserved;
    char title[64];
} ArtHeader;
typedef struct {
    char name[PICTURE_COUNT][PHOTO_NAME];
    unsigned char present[PICTURE_COUNT];
} PictureIndex;

static int make_directory(const char *dir)
{
    struct stat st;
    if(!mkdir(dir,0777))return 0;
    return errno==EEXIST && !(stat)(dir,&st) && S_ISDIR(st.st_mode) ? 0:-1;
}
static int library_path(char path[PATH_CAP],const char *relative,int create)
{
    char base[PATH_CAP];
#if defined(__PSP__) && JGR_PORTABLE_ASSETS
    if(portable_assets_resolve(base,"jgr_story.sav",create))return -1;
    char *slash=strrchr(base,'/');if(!slash)return -1;
    *slash=0;
#else
    strcpy(base,".");
#endif
    char root[PATH_CAP];
    if(snprintf(root,sizeof root,"%s/GRAFFITI",base)>=(int)sizeof root)return -1;
    if(create && make_directory(root))return -1;
    return snprintf(path,PATH_CAP,"%s/%s",root,relative)<PATH_CAP ? 0:-1;
}
static int picture_name(const char *name)
{
    size_t n=strlen(name);
    if(n<5 || n>=PHOTO_NAME || name[0]=='.')return 0;
    for(size_t i=0;i<n;i++)if((unsigned char)name[i]<32 || strchr("/\\:",name[i]))return 0;
    const char *dot=strrchr(name,'.');
    return dot && (!strcasecmp(dot,".jpg") || !strcasecmp(dot,".jpeg"));
}
static unsigned id_kind(unsigned id)
{return id==GRAFFITI_EDITOR_ID ? GRAFFITI_DESIGN:GRAFFITI_PICTURE;}

static int art_path(char path[PATH_CAP],unsigned size,unsigned id,const char *suffix,int create)
{
    if(size>2 || id<GRAFFITI_BUILTINS || id>GRAFFITI_LAST_ID)return -1;
    char file[32];
    snprintf(file,sizeof file,"%c%03u.tag%s","sml"[size],id,suffix);
    return library_path(path,file,create);
}
static uint32_t header_crc(const ArtHeader *h)
{
    return jgr_crc32_add(UINT32_MAX,&h->size,sizeof *h-8);
}
static FILE *open_art(unsigned size,unsigned id,const char *suffix,ArtHeader *h)
{
    char path[PATH_CAP];
    if(art_path(path,size,id,suffix,0))return NULL;
    FILE *f=(fopen)(path,"rb");if(!f)return NULL;
    unsigned bytes=graffiti_texture_bytes(size);
    if(id_kind(id)==GRAFFITI_PICTURE)bytes+=graffiti_texture_pixels(size);
    if(fread(h,1,sizeof *h,f)==sizeof *h && !memcmp(h->magic,"JGA1",4) &&
       h->size==size && h->id==id && h->erase<=GRAFFITI_ERASE_MAX &&
       !h->reserved && memchr(h->title,0,sizeof h->title) &&
       !fseek(f,0,SEEK_END) && ftell(f)==(long)(sizeof *h+bytes) &&
       !fseek(f,sizeof *h,SEEK_SET))return f;
    fclose(f);return NULL;
}
/* With NULL pixels, this also verifies a candidate backup before publication. */
static int read_art(unsigned size,unsigned id,const char *suffix,ArtHeader *h,
                    unsigned short *pixels,unsigned char *dist,int apply)
{
    FILE *f=open_art(size,id,suffix,h);if(!f)return -1;
    unsigned bytes=graffiti_texture_bytes(size),count=bytes/2;
    unsigned char buffer[2048];
    uint32_t crc=header_crc(h);
    for(unsigned stream=0;stream<(id_kind(id)==GRAFFITI_PICTURE ? 2u:1u);stream++) {
        unsigned n=stream ? count:bytes;
        unsigned char *dst=stream ? dist:(unsigned char *)pixels;
        for(unsigned at=0;at<n;) {
            unsigned chunk=n-at;
            if(chunk>sizeof buffer)chunk=sizeof buffer;
            unsigned char *p=dst ? dst+at:buffer;
            if(fread(p,1,chunk,f)!=chunk){fclose(f);return -1;}
            crc=jgr_crc32_add(crc,p,chunk);
            if(stream && apply && pixels && h->erase) {
                unsigned threshold=16u*h->erase;
                for(unsigned j=0;j<chunk;j++)if(p[j]<=threshold)pixels[at+j]=0;
            }
            at+=chunk;
        }
    }
    int closed=fclose(f);
    return !closed && (crc^UINT32_MAX)==h->crc ? 0:-1;
}
static int saved_art(unsigned size,unsigned id,ArtHeader *h,unsigned short *pixels,
                     unsigned char *dist,int apply)
{
    return !read_art(size,id,"",h,pixels,dist,apply) ||
           !read_art(size,id,".bak",h,pixels,dist,apply) ? 0:-1;
}
static int save_art(unsigned size,unsigned id,const char *title,unsigned erase,
                    const unsigned short *pixels,const unsigned char *dist)
{
    char target[PATH_CAP],temp[PATH_CAP],backup[PATH_CAP];
    if(art_path(target,size,id,"",1) || art_path(temp,size,id,".tmp",0) ||
       art_path(backup,size,id,".bak",0))return -1;
    ArtHeader h={{'J','G','A','1'},0,size,id,erase,0,{0}};
    snprintf(h.title,sizeof h.title,"%s",title);
    unsigned count=graffiti_texture_pixels(size);
    uint32_t crc=jgr_crc32_add(header_crc(&h),pixels,count*2);
    if(dist)crc=jgr_crc32_add(crc,dist,count);
    h.crc=crc^UINT32_MAX;
    FILE *f=(fopen)(temp,"wb");if(!f)return -1;
    int ok=fwrite(&h,1,sizeof h,f)==sizeof h && fwrite(pixels,2,count,f)==count &&
           (!dist || fwrite(dist,1,count,f)==count);
    if(fclose(f))ok=0;
    if(!ok || read_art(size,id,".tmp",&h,NULL,NULL,0))goto failure;
    struct stat st;
    if(!(stat)(target,&st)) {
        if(!read_art(size,id,"",&h,NULL,NULL,0)) {
            if((remove)(backup) && errno!=ENOENT)goto failure;
            if((rename)(target,backup))goto failure;
        } else if((remove)(target))goto failure; /* retain a good backup */
    } else if(errno!=ENOENT)goto failure;
    if(!(rename)(temp,target))return 0;
failure:
    (remove)(temp);
    return -1;
}
int graffiti_art_save(unsigned size,const char *name,const unsigned short *pixels)
{
    if(size>2 || !name || !pixels || save_art(size,GRAFFITI_EDITOR_ID,
       *name ? name:"Original Graffiti",0,pixels,NULL))return -1;
    return GRAFFITI_EDITOR_ID;
}

static int art_info(unsigned size,unsigned id,GraffitiEntry *entry)
{
    ArtHeader h;
    FILE *f=open_art(size,id,"",&h);
    if(!f)f=open_art(size,id,".bak",&h);
    if(!f)return -1;
    fclose(f);
    entry->id=id;entry->kind=id_kind(id);entry->erase=h.erase;
    memcpy(entry->name,h.title,sizeof entry->name);
    return 0;
}
int graffiti_art_has_design(unsigned size)
{
    GraffitiEntry entry;
    return !art_info(size,GRAFFITI_EDITOR_ID,&entry);
}

/* IDs are immutable once published. The menu can rescan a directory added
   over USB without ever changing an old campaign's selected picture. Each
   small reference is published by rename; decoding only happens on use. */
static int reference_path(char path[PATH_CAP],unsigned id,const char *suffix)
{
    char file[32];
    snprintf(file,sizeof file,"P%03u.ref%s",id,suffix);
    return library_path(path,file,0);
}
static int read_reference(unsigned id,char name[PHOTO_NAME])
{
    char path[PATH_CAP];
    if(reference_path(path,id,""))return -1;
    FILE *f=(fopen)(path,"rb");if(!f)return -1;
    size_t n=fread(name,1,PHOTO_NAME,f);
    int ok=!ferror(f) && n>0 && n<PHOTO_NAME && !memchr(name,0,n);
    fclose(f);
    if(!ok)return -1;
    name[n]=0;return picture_name(name)?0:-1;
}
static int write_reference(unsigned id,const char *name)
{
    char path[PATH_CAP],temp[PATH_CAP];
    if(reference_path(path,id,"") || reference_path(temp,id,".tmp"))return -1;
    FILE *f=(fopen)(temp,"wb");if(!f)return -1;
    size_t n=strlen(name);int ok=fwrite(name,1,n,f)==n;
    if(fclose(f))ok=0;
    if(ok && !(rename)(temp,path))return 0;
    (remove)(temp);return -1;
}
static void discover_pictures(PictureIndex *index)
{
    char path[PATH_CAP];
    if(library_path(path,".",1))return;
    DIR *d=opendir(path);if(!d)return;
    struct dirent *e;
    while((e=readdir(d))) {
        const char *n=e->d_name;
        if(strlen(n)!=8 || toupper((unsigned char)n[0])!='P' || strcasecmp(n+4,".ref") ||
           !isdigit((unsigned char)n[1]) || !isdigit((unsigned char)n[2]) || !isdigit((unsigned char)n[3]))continue;
        unsigned id=(n[1]-'0')*100+(n[2]-'0')*10+(n[3]-'0');
        if(id<GRAFFITI_FIRST_PICTURE || id>GRAFFITI_LAST_ID)continue;
        char *slot=index->name[id-GRAFFITI_FIRST_PICTURE];
        if(read_reference(id,slot))strcpy(slot,"?"); /* reserve damaged entries */
    }
    closedir(d);
    if(library_path(path,"IMPORT",0) || make_directory(path))return;
    d=opendir(path);if(!d)return;
    while((e=readdir(d))) {
        if(!picture_name(e->d_name))continue;
        unsigned free_slot=PICTURE_COUNT,slot=0;
        for(;slot<PICTURE_COUNT;slot++) {
            if(!strcasecmp(index->name[slot],e->d_name))break;
            if(!index->name[slot][0] && free_slot==PICTURE_COUNT)free_slot=slot;
        }
        if(slot==PICTURE_COUNT) {
            slot=free_slot;
            if(slot==PICTURE_COUNT || write_reference(GRAFFITI_FIRST_PICTURE+slot,e->d_name))continue;
            strcpy(index->name[slot],e->d_name);
        }
        index->present[slot]=1;
    }
    closedir(d);
}
int graffiti_art_list(unsigned size,GraffitiEntry *entries,int capacity)
{
    if(size>2 || !entries || capacity<=0)return 0;
    int used=!art_info(size,GRAFFITI_EDITOR_ID,entries);
    PictureIndex *index=calloc(1,sizeof *index);
    if(!index)return used;
    discover_pictures(index);
    for(unsigned slot=0;slot<PICTURE_COUNT && used<capacity;slot++) {
        if(!index->name[slot][0])continue;
        unsigned id=GRAFFITI_FIRST_PICTURE+slot;
        GraffitiEntry *e=entries+used;
        if(art_info(size,id,e)) {
            if(!index->present[slot])continue;
            e->kind=GRAFFITI_PICTURE;e->id=id;e->erase=0;
            snprintf(e->name,sizeof e->name,"%s",index->name[slot]);
        }
        used++;
    }
    free(index);
    return used;
}
static int import_photo(unsigned size,unsigned id,unsigned short *out,unsigned char *dist,unsigned erase)
{
    char name[PHOTO_NAME],relative[PHOTO_NAME+8],path[PATH_CAP];
    if(read_reference(id,name))return -1;
    snprintf(relative,sizeof relative,"IMPORT/%s",name);
    if(library_path(path,relative,0))return -1;
    int error=graffiti_jpeg_read(path,size,out,dist);
    return error ? error:save_art(size,id,name,erase,out,dist);
}
/* A negative erase preserves an existing picture's setting during selection. */
static int prepare_picture(unsigned size,unsigned id,int erase)
{
    if(size>2 || id<GRAFFITI_FIRST_PICTURE || id>GRAFFITI_LAST_ID)return -1;
    unsigned count=graffiti_texture_pixels(size);
    unsigned short *pixels=malloc(3*count);
    if(!pixels)return -1;
    unsigned char *dist=(unsigned char *)(pixels+count);
    ArtHeader h;int err;
    if(saved_art(size,id,&h,pixels,dist,0))err=import_photo(size,id,pixels,dist,erase<0 ? 0:erase);
    else err=erase<0 || h.erase==erase ? 0:save_art(size,id,h.title,erase,pixels,dist);
    free(pixels);return err;
}
int graffiti_art_import_picture(unsigned size,unsigned id)
{
    return prepare_picture(size,id,-1);
}
int graffiti_art_set_erase(unsigned size,unsigned id,unsigned erase)
{
    return erase<=GRAFFITI_ERASE_MAX ? prepare_picture(size,id,(int)erase):-1;
}

static FILE *open_builtin(unsigned size,unsigned id,char path[64])
{
    if(size>2 || id>=GRAFFITI_BUILTINS)return NULL;
    snprintf(path,64,"grf/%c%02u.bin","sml"[size],id);
    FILE *f=fopen(path,"rb");
    if(!f)return NULL;
    if(fseek(f,0,SEEK_END) || ftell(f)!=(long)graffiti_texture_bytes(size) ||
       fseek(f,0,SEEK_SET)){fclose(f);return NULL;}
    return f;
}
int graffiti_art_available(unsigned size,unsigned id,char missing[64])
{
    if(id<GRAFFITI_BUILTINS) {
        FILE *f=open_builtin(size,id,missing);if(!f)return 0;
        fclose(f);return 1;
    }
    snprintf(missing,64,"saved graffiti size %u, id %u",size,id);
    ArtHeader h;
    return !saved_art(size,id,&h,NULL,NULL,0);
}
unsigned short *graffiti_art_load(unsigned size,unsigned id)
{
    unsigned count=graffiti_texture_pixels(size);
    if(!count || id>GRAFFITI_LAST_ID)return NULL;
    unsigned short *pixels=memalign(16,count*2);
    if(!pixels)return NULL;
    if(id<GRAFFITI_BUILTINS) {
        char path[64];FILE *f=open_builtin(size,id,path);
        if(!f)goto bad;
        int ok=fread(pixels,2,count,f)==count;
        fclose(f);if(!ok)goto bad;
        for(unsigned i=0;i<count;i++) {
            unsigned c=pixels[i];
            pixels[i]=(c&0xf0f0u)|((c>>8)&15u)|((c&15u)<<8);
            if(!(i&4095))asset_progress();
        }
    } else {
        ArtHeader h;
        if(saved_art(size,id,&h,pixels,NULL,1))goto bad;
    }
#if defined(JGR_TEST_GRAFFITI_WRITEBACK) && !defined(__PSP__)
    extern void sceKernelDcacheWritebackRange(const void *,unsigned);
#endif
#if defined(__PSP__) || defined(JGR_TEST_GRAFFITI_WRITEBACK)
    sceKernelDcacheWritebackRange(pixels,count*2);
#endif
    return pixels;
bad:
    free(pixels);return NULL;
}
