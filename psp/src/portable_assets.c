/* Cached asset verification and first-launch device-setup orchestration. */
#define JGR_PORTABLE_ASSETS_IMPLEMENTATION 1
#include "portable_assets.h"
#include "portable_crc32.h"
#include "portable_install.h"
/* The force-included header precedes the implementation guard above. */
#undef fopen
#undef stat
#undef remove
#undef rename
#undef sceIoOpen
#undef sceIoGetstat
#undef sceIoRemove
#undef sceIoRename

#if JGR_PORTABLE_ASSETS
#ifndef JGR_PORTABLE_IDENTITY_HEADER
#define JGR_PORTABLE_IDENTITY_HEADER "portable_asset_identity.h"
#endif
#include JGR_PORTABLE_IDENTITY_HEADER
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#if JGR_BUNDLED_RUNTIME
#include "portable_bundle.h"
#endif
#if JGR_DEVICE_SETUP
#include "portable_models_jobs.h"
#include "portable_stage.h"
#include "portable_replay_session.h"
#include "portable_setup_report.h"
#endif
#if JGR_DEVICE_SETUP && JGR_SETUP_ME
#include "portable_setup_me.h"
#endif
#if JGR_DEVICE_SETUP && JGR_SETUP_CRASH
#include "crash.h"
#endif
#ifdef __PSP__
#include <pspiofilemgr.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspthreadman.h>
#include <psppower.h>
#include "gfx_buffer.h"
#endif

#define MANIFEST_NAME "data/assets/assets-manifest.txt"
#define SEAL_NAME "data/cache/assets.checked"
#define SEAL_TEMP "data/cache/assets.checked.tmp"
#define MAX_MANIFEST_BYTES (4u*1024u*1024u)
#define MAX_ASSET_COUNT 20000u
#define VERIFY_READ_BYTES (128u*1024u)
static char app_root[512];
static unsigned app_root_length;
#ifdef __PSP__
static char save_root[JGR_PORTABLE_PATH_MAX];
static unsigned save_root_length;
static void save_root_init(void)
{
    save_root_length=0;
    if((!strncmp(app_root,"ms0:",4) || !strncmp(app_root,"ef0:",4)) &&
       (!app_root[4] || app_root[4]=='/')) {
        snprintf(save_root,sizeof save_root,"%.4s/PSP/SAVEDATA/JGR_PORTABLE",app_root);
        save_root_length=(unsigned)strlen(save_root);
    }
}
static int save_directory_prepare(void);
#endif
static int assets_ready;
static int setup_beta1_upgrade;
/* Beta1's native-v1 manifest (main, 55f265f). This only selects setup copy;
 * it never makes an older file or completion record valid for this build. */
static int setup_is_beta1_upgrade(uint32_t crc)
{return crc==0xb1827734u && crc!=JGR_ASSET_MANIFEST_CRC32;}
#include "portable_setup_error.inc"
static volatile int setup_exit_requested;
void portable_assets_setup_request_exit(void)
{
    setup_exit_requested=1;
#if JGR_DEVICE_SETUP && JGR_SETUP_ME
    jgr_setup_me_note_exit();
#endif
}
int portable_assets_setup_exiting(void){return setup_exit_requested;}
static void setup_power_tick(void)
{
#ifdef __PSP__
    static unsigned last;unsigned now=sceKernelGetSystemTimeLow();
    if(!last || now-last>=1000000u){scePowerTick(0);last=now;}
#endif
}
int portable_assets_chdir_application(const char *root)
{
    char path[JGR_PORTABLE_PATH_MAX];size_t n=root?strlen(root):0;
    if(!n || n+2>sizeof path || !(root[0]=='/' || !strncmp(root,"ms0:/",5) ||
       !strncmp(root,"ef0:/",5) || !strncmp(root,"umd0:/",6) || !strcmp(root,"ms0:") ||
       !strcmp(root,"ef0:") || !strcmp(root,"umd0:")))return PORTABLE_ASSETS_PATH;
    memcpy(path,root,n+1);if(path[n-1]==':'){path[n++]='/';path[n]=0;}
    return chdir(path)?PORTABLE_ASSETS_PATH:0;
}

/* Full file CRCs run only during installation validation; gameplay opens
   never hash or stat assets. */
static uint32_t crc_update(uint32_t crc,const void *data,size_t n)
{return jgr_crc32_add(crc,data,n);}
static int safe_relative(const char *name)
{
    if(!name || !*name || strlen(name)>=JGR_PORTABLE_NAME_MAX)return 0;
    const char *component=name;
    for(const char *p=name;;p++) {
        unsigned char c=(unsigned char)*p;
        if(!c || c=='/') {
            size_t n=(size_t)(p-component);
            if(!n || (n==1 && component[0]=='.') ||
               (n==2 && component[0]=='.' && component[1]=='.'))return 0;
            if(!c)return 1;
            component=p+1;
        } else if(!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
                    (c>='0' && c<='9') || c=='_' || c=='-' || c=='.'))return 0;
    }
}
static int app_path(char out[JGR_PORTABLE_PATH_MAX],const char *relative)
{
    size_t n=strlen(relative);
    if(!app_root_length || app_root_length+1+n>=JGR_PORTABLE_PATH_MAX)return -1;
    memcpy(out,app_root,app_root_length);out[app_root_length]='/';
    memcpy(out+app_root_length+1,relative,n+1);return 0;
}
static int prefixed_path(char out[JGR_PORTABLE_PATH_MAX],const char *prefix,
                         const char *name)
{
    size_t p=strlen(prefix),n=strlen(name),start=app_root_length+1;
    if(!app_root_length || start+p+n>=JGR_PORTABLE_PATH_MAX)return -1;
    memcpy(out,app_root,app_root_length);out[app_root_length]='/';
    memcpy(out+start,prefix,p);memcpy(out+start+p,name,n+1);return 0;
}
/* An asset is kept in its sub-folder of data/assets: JGR_ASSET_BUCKETED. */
static int asset_path(char out[JGR_PORTABLE_PATH_MAX],const char *name)
{
    char prefix[16]="data/assets/";
    jgr_asset_bucket_prefix(prefix+12,name);
    return prefixed_path(out,prefix,name);
}
enum { PATH_ASSET,PATH_LOG,PATH_CACHE,PATH_SAVE };
static int category(const char *name)
{
    if(!strncmp(name,"jgr_story.sav",13) &&
       (!name[13] || !strcmp(name+13,".tmp") || !strcmp(name+13,".bak")))return PATH_SAVE;
    if(!strncmp(name,"jgr_",4))return PATH_LOG;
    if(!strncmp(name,"shot_",5) || !strcmp(name,"shot.raw") || !strcmp(name,"shot2.raw") ||
       !strcmp(name,"shot3.raw") || !strcmp(name,"shot4.raw") || !strncmp(name,"route_save_fixture.sav",22) ||
       !strcmp(name,"level.txt") || (!strchr(name,'.') && !strchr(name,'/')))return PATH_CACHE;
    return PATH_ASSET;
}
int portable_assets_resolve(char out[JGR_PORTABLE_PATH_MAX],const char *name,
                            int writing)
{
    static const char *prefix[]={"data/assets/","data/log/","data/cache/"};
    if(!name || !app_root_length){errno=EINVAL;return -1;}
    int kind=-1;
#ifdef __PSP__
    if(save_root_length && !strncmp(name,save_root,save_root_length) && name[save_root_length]=='/') {
        kind=PATH_SAVE;name+=save_root_length+1;
    } else
#endif
    if(!strncmp(name,app_root,app_root_length) && name[app_root_length]=='/')
        name+=app_root_length+1;
    for(unsigned i=0;kind<0 && i<sizeof prefix/sizeof *prefix;i++) {
        size_t n=strlen(prefix[i]);
        if(!strncmp(name,prefix[i],n)){kind=(int)i;name+=n;break;}
    }
    if(!safe_relative(name)){errno=EINVAL;return -1;}
    if(kind<0)kind=category(name);
    if(kind==PATH_ASSET && (writing || !assets_ready)){errno=EACCES;return -1;}
    if(kind==PATH_SAVE) {
#ifdef __PSP__
        if(!save_root_length){errno=EINVAL;return -1;}
        size_t n=strlen(name);
        if(save_root_length+1+n>=JGR_PORTABLE_PATH_MAX){errno=EINVAL;return -1;}
        if(writing && save_directory_prepare())return -1;
        memcpy(out,save_root,save_root_length);out[save_root_length]='/';
        memcpy(out+save_root_length+1,name,n+1);return 0;
#else
        errno=EACCES;return -1;
#endif
    }
    return kind==PATH_ASSET ? asset_path(out,name):prefixed_path(out,prefix[kind],name);
}
FILE *portable_assets_fopen(const char *name,const char *mode)
{
    char path[JGR_PORTABLE_PATH_MAX];
    int writing=mode && (strchr(mode,'w') || strchr(mode,'a') || strchr(mode,'+'));
    if(!mode || portable_assets_resolve(path,name,writing)<0)return NULL;
    return fopen(path,mode);
}
int portable_assets_stat(const char *name,struct stat *value)
{char path[JGR_PORTABLE_PATH_MAX];return portable_assets_resolve(path,name,0)<0 ? -1:stat(path,value);}
int portable_assets_remove(const char *name)
{char path[JGR_PORTABLE_PATH_MAX];return portable_assets_resolve(path,name,1)<0 ? -1:remove(path);}
int portable_assets_rename(const char *from,const char *to)
{
    char a[JGR_PORTABLE_PATH_MAX],b[JGR_PORTABLE_PATH_MAX];
    return portable_assets_resolve(a,from,1)<0 || portable_assets_resolve(b,to,1)<0 ? -1:rename(a,b);
}
#ifdef __PSP__
SceUID portable_assets_sce_open(const char *name,int flags,SceMode mode)
{
    char path[JGR_PORTABLE_PATH_MAX];
    /* PSP_O_RDONLY=1, WRONLY=2, RDWR=3: bit 2 identifies either write mode. */
    int writing=flags&(PSP_O_WRONLY|PSP_O_CREAT|PSP_O_TRUNC|PSP_O_APPEND);
    if(portable_assets_resolve(path,name,writing)<0)return (int)0x80010016u;
    return sceIoOpen(path,flags,mode);
}
int portable_assets_sce_stat(const char *name,SceIoStat *value)
{char path[JGR_PORTABLE_PATH_MAX];return portable_assets_resolve(path,name,0)<0 ? (int)0x80010016u:sceIoGetstat(path,value);}
int portable_assets_sce_remove(const char *name)
{char path[JGR_PORTABLE_PATH_MAX];return portable_assets_resolve(path,name,1)<0 ? (int)0x80010016u:sceIoRemove(path);}
int portable_assets_sce_rename(const char *from,const char *to)
{
    char a[JGR_PORTABLE_PATH_MAX],b[JGR_PORTABLE_PATH_MAX];
    return portable_assets_resolve(a,from,1)<0 || portable_assets_resolve(b,to,1)<0 ? (int)0x80010016u:sceIoRename(a,b);
}
#endif

static int failure(PortableAssetsResult *r,int code,const char *name)
{
    r->status=code;
    if(name){size_t n=strlen(name);if(n>=sizeof r->file)n=sizeof r->file-1;memcpy(r->file,name,n);r->file[n]=0;}
    return code;
}
static int read_line(FILE *f,char line[256])
{
    if(!fgets(line,256,f))return 0;
    size_t n=strlen(line);
    if(!n || line[n-1]!='\n' || memchr(line,'\r',n))return -1;
    line[n-1]=0;return 1;
}
static int decimal(const char **p,unsigned *out)
{
    const char *s=*p;unsigned n=0;
    if(*s<'0' || *s>'9')return 0;
    do{unsigned digit=(unsigned)(*s-'0');if(n>(0x7fffffffu-digit)/10)return 0;n=n*10+digit;s++;}
    while(*s>='0' && *s<='9');
    *p=s;*out=n;return 1;
}
static int manifest_header(FILE *f,PortableAssetsResult *r)
{
    char line[256];unsigned value;const char *p;
    if(read_line(f,line)!=1)return failure(r,PORTABLE_ASSETS_INVALID_MANIFEST,MANIFEST_NAME);
    if(strcmp(line,"JGR_ASSETS 1"))return failure(r,PORTABLE_ASSETS_VERSION,MANIFEST_NAME);
    if(read_line(f,line)!=1 || strncmp(line,"layout ",7))return failure(r,PORTABLE_ASSETS_INVALID_MANIFEST,MANIFEST_NAME);
    p=line+7;
    if(!decimal(&p,&value) || *p)return failure(r,PORTABLE_ASSETS_INVALID_MANIFEST,MANIFEST_NAME);
    if(value!=JGR_ASSET_LAYOUT_VERSION)return failure(r,PORTABLE_ASSETS_VERSION,MANIFEST_NAME);
    if(read_line(f,line)!=1 || strncmp(line,"count ",6))return failure(r,PORTABLE_ASSETS_INVALID_MANIFEST,MANIFEST_NAME);
    p=line+6;
    if(!decimal(&p,&value) || *p || !value || value>MAX_ASSET_COUNT)
        return failure(r,PORTABLE_ASSETS_INVALID_MANIFEST,MANIFEST_NAME);
    if(value!=JGR_ASSET_FILE_COUNT)return failure(r,PORTABLE_ASSETS_IDENTITY,MANIFEST_NAME);
    r->files=value;return 0;
}
static int manifest_entry(FILE *f,char name[JGR_PORTABLE_NAME_MAX],unsigned *bytes,
                          unsigned *crc)
{
    char line[256];const char *p=line;unsigned value=0;
    if(read_line(f,line)!=1 || !decimal(&p,bytes) || *p++!=' ')return -1;
    for(unsigned i=0;i<8;i++) {
        unsigned char c=(unsigned char)*p++;unsigned digit;
        if(c>='0' && c<='9')digit=c-'0';
        else if(c>='a' && c<='f')digit=c-'a'+10;
        else if(c>='A' && c<='F')digit=c-'A'+10;
        else return -1;
        value=value*16+digit;
    }
    if(*p++!=' ' || !safe_relative(p))return -1;
    /* Manifest entries name content, never runtime-owned trees or files. */
    if(!strncmp(p,"data/",5) || category(p)!=PATH_ASSET)return -1;
    memcpy(name,p,strlen(p)+1);*crc=value;return 0;
}
static int crc_file(FILE *f,uint32_t *out,unsigned *bytes,unsigned limit,char *bulk)
{
    char local[4096],*buffer=bulk?bulk:local;
    size_t capacity=bulk?VERIFY_READ_BYTES:sizeof local;
    uint32_t crc=0xffffffffu;unsigned total=0;
    while(!setup_exit_requested) {
        /* Include the EOF check in the last read, including for short files. */
        size_t request=capacity;
        if(limit-total<capacity)request=(size_t)(limit-total)+1;
        size_t n=fread(buffer,1,request,f);
        if(n>limit-total)return PORTABLE_ASSETS_IO;
        for(size_t offset=0;offset<n;offset+=sizeof local) {
            if(setup_exit_requested)return PORTABLE_ASSETS_CANCELLED;
            size_t count=n-offset;
            if(count>sizeof local)count=sizeof local;
            setup_power_tick();
            crc=crc_update(crc,buffer+offset,count);
        }
        total+=(unsigned)n;
        if(n<request)break;
    }
    if(setup_exit_requested)return PORTABLE_ASSETS_CANCELLED;
    if(ferror(f))return PORTABLE_ASSETS_IO;
    *out=crc^0xffffffffu;*bytes=total;return 0;
}
static int make_directory(const char *relative)
{
    char path[JGR_PORTABLE_PATH_MAX];struct stat info;
    if(app_path(path,relative)<0)return -1;
    if(mkdir(path,0777)==0)return 0;
    return errno==EEXIST && stat(path,&info)==0 && S_ISDIR(info.st_mode) ? 0:-1;
}
#ifdef __PSP__
static int save_directory_prepare(void)
{
    /* Prepare directories only for save writes. Save storage errors must not
       invalidate asset receipts or send a completed install into setup. */
    static const char *directory[]={"PSP","PSP/SAVEDATA","PSP/SAVEDATA/JGR_PORTABLE"};
    for(unsigned i=0;i<sizeof directory/sizeof *directory;i++) {
        char path[64];struct stat info;
        snprintf(path,sizeof path,"%.4s/%s",app_root,directory[i]);
        if(stat(path,&info)==0) {
            if(!S_ISDIR(info.st_mode)){errno=ENOTDIR;return -1;}
        } else if(errno!=ENOENT || mkdir(path,0777))return -1;
    }
    return 0;
}
#endif
static uint32_t metadata_add(uint32_t crc,const struct stat *info,const char *name)
{
    /* Serialize fields, not platform-specific stat padding. FAT timestamp
       granularity applies: this is a cache invalidator, not authentication. */
    uint64_t fields[2]={(uint64_t)info->st_size,(uint64_t)info->st_mtime};
    crc=crc_update(crc,name,strlen(name)+1);
    for(unsigned i=0;i<2;i++)for(unsigned j=0;j<8;j++) {
        unsigned char b=(unsigned char)(fields[i]>>(j*8));crc=crc_update(crc,&b,1);
    }
    return crc;
}
static int verify_manifest(FILE *f,PortableAssetsResult *r,uint32_t *metadata,
                         void (*progress)(unsigned,unsigned,const char *),
                         JgrInstallPrefix *checked,char *read_buffer)
{
    if(fseek(f,0,SEEK_SET) || manifest_header(f,r)<0)return r->status ? r->status:failure(r,PORTABLE_ASSETS_IO,MANIFEST_NAME);
    uint32_t stamp=0xffffffffu;
    for(unsigned i=0;i<r->files;i++) {
        char name[JGR_PORTABLE_NAME_MAX],path[JGR_PORTABLE_PATH_MAX];
        unsigned bytes,crc;struct stat info;
        if(setup_exit_requested)return failure(r,PORTABLE_ASSETS_CANCELLED,NULL);
        if(manifest_entry(f,name,&bytes,&crc)<0)return failure(r,PORTABLE_ASSETS_INVALID_MANIFEST,MANIFEST_NAME);
        if(asset_path(path,name)<0)return failure(r,PORTABLE_ASSETS_PATH,name);
        if(stat(path,&info)<0 || !S_ISREG(info.st_mode))return failure(r,PORTABLE_ASSETS_MISSING_FILE,name);
        if(info.st_size<0 || (uint64_t)info.st_size!=bytes)return failure(r,PORTABLE_ASSETS_SIZE,name);
        stamp=metadata_add(stamp,&info,name);
        {
            FILE *asset=fopen(path,"rb");uint32_t actual;unsigned total;
            if(!asset)return failure(r,PORTABLE_ASSETS_MISSING_FILE,name);
            /* Read directly into the shared verification buffer. The CRC
             * loop still services HOME and power between 4 KiB chunks. */
            if(setvbuf(asset,NULL,_IONBF,0)){
                fclose(asset);return failure(r,PORTABLE_ASSETS_IO,name);
            }
            int status=crc_file(asset,&actual,&total,bytes,read_buffer);
            if(fclose(asset) && !status)status=PORTABLE_ASSETS_IO;
            if(status)return failure(r,status,name);
            if(total!=bytes)return failure(r,PORTABLE_ASSETS_SIZE,name);
            if(checked)jgr_install_prefix_add(checked,name,bytes,crc);
            if(actual!=crc){
                if(checked)checked->last_mismatch=1;
                return failure(r,PORTABLE_ASSETS_CHECKSUM,name);
            }
        }
        if(progress && (i==0 || i+1==r->files || !(i&31)))progress(i+1,r->files,name);
    }
    if(fgetc(f)!=EOF || ferror(f))return failure(r,PORTABLE_ASSETS_INVALID_MANIFEST,MANIFEST_NAME);
    *metadata=stamp^0xffffffffu;return 0;
}
static int seal_matches(const uint32_t *metadata)
{
    char path[JGR_PORTABLE_PATH_MAX],expected[128],actual[128];
    if(app_path(path,SEAL_NAME)<0)return 0;
    int length=snprintf(expected,sizeof expected,"JGR_CHECKED 1\n%08x %u %u ",
                        JGR_ASSET_MANIFEST_CRC32,JGR_ASSET_LAYOUT_VERSION,JGR_ASSET_FILE_COUNT);
    FILE *f=fopen(path,"rb");if(!f)return 0;
    size_t n=fread(actual,1,sizeof actual,f);int bad=ferror(f);if(fclose(f))bad=1;
    if(bad || length<=0 || (size_t)length+9!=n || memcmp(actual,expected,(size_t)length) ||
       actual[n-1]!='\n')return 0;
    uint32_t stamp=0;
    for(unsigned i=0;i<8;i++){
        unsigned char c=(unsigned char)actual[length+i];unsigned digit;
        if(c>='0' && c<='9')digit=c-'0';
        else if(c>='a' && c<='f')digit=c-'a'+10;
        else return 0;
        stamp=stamp*16+digit;
    }
    /* The seal records a successful installation of this build's assets.
       Its metadata fingerprint is compared only when explicitly checking
       the installed files. */
    return !metadata || stamp==*metadata;
}
static int seal_invalidate(void)
{
    char path[JGR_PORTABLE_PATH_MAX];
    if(app_path(path,SEAL_NAME)<0 || (remove(path) && errno!=ENOENT))return -1;
    if(app_path(path,SEAL_TEMP)<0 || (remove(path) && errno!=ENOENT))return -1;
    return 0;
}
static int seal_write(uint32_t metadata)
{
    char path[JGR_PORTABLE_PATH_MAX],temporary[JGR_PORTABLE_PATH_MAX],body[128];
    if(app_path(path,SEAL_NAME)<0 || app_path(temporary,SEAL_TEMP)<0)return 0;
    int n=snprintf(body,sizeof body,"JGR_CHECKED 1\n%08x %u %u %08x\n",
                   JGR_ASSET_MANIFEST_CRC32,JGR_ASSET_LAYOUT_VERSION,JGR_ASSET_FILE_COUNT,(unsigned)metadata);
    FILE *f=fopen(temporary,"wb");if(!f)return 0;
    int bad=fwrite(body,1,(size_t)n,f)!=(size_t)n;
    if(fflush(f))bad=1;
    if(fclose(f))bad=1;
    /* PSP FAT rename does not replace files. Removing only a prior cache is
       safe; a power loss here simply requires verification next launch. */
    if(!bad && remove(path) && errno!=ENOENT)bad=1;
    if(!bad && rename(temporary,path))bad=1;
    if(bad)remove(temporary);
    return !bad;
}
static int assets_init(PortableAssetsResult *r,
                       void (*progress)(unsigned,unsigned,const char *),int verified_install,
                       JgrInstallPrefix *checked)
{
    if(checked)*checked=(JgrInstallPrefix){0};
    if(!r)return PORTABLE_ASSETS_IO;
    memset(r,0,sizeof *r);assets_ready=0;app_root_length=0;setup_beta1_upgrade=0;
#ifdef __PSP__
    save_root_length=0;
#endif
    if(setup_exit_requested)return failure(r,PORTABLE_ASSETS_CANCELLED,NULL);
    if(!getcwd(app_root,sizeof app_root))return failure(r,PORTABLE_ASSETS_PATH,NULL);
    app_root_length=(unsigned)strlen(app_root);
    while(app_root_length>1 && app_root[app_root_length-1]=='/')app_root[--app_root_length]=0;
#ifdef __PSP__
    save_root_init();
#endif
    if(make_directory("data") || make_directory("data/log") ||
       make_directory("data/cache"))return failure(r,PORTABLE_ASSETS_IO,"data/");
    if(verified_install && seal_invalidate()<0)return failure(r,PORTABLE_ASSETS_IO,SEAL_NAME);
    char path[JGR_PORTABLE_PATH_MAX];
    if(app_path(path,MANIFEST_NAME)<0)return failure(r,PORTABLE_ASSETS_PATH,MANIFEST_NAME);
    FILE *f=fopen(path,"rb");if(!f)return failure(r,PORTABLE_ASSETS_MISSING_MANIFEST,MANIFEST_NAME);
    uint32_t crc=0,metadata=0;unsigned bytes=0;
    int result=manifest_header(f,r);
    if(!result) {
        int status=fseek(f,0,SEEK_SET)?PORTABLE_ASSETS_IO:crc_file(f,&crc,&bytes,MAX_MANIFEST_BYTES,NULL);
        if(status)result=failure(r,status,MANIFEST_NAME);
    }
    if(!result)setup_beta1_upgrade=setup_is_beta1_upgrade(crc);
    if(!result && crc!=JGR_ASSET_MANIFEST_CRC32)result=failure(r,PORTABLE_ASSETS_IDENTITY,MANIFEST_NAME);
    /* The installer publishes this record only after successful validation.
       Rechecking 1,892 Memory Stick entries here costs over a minute and is
       repeated in the game executable. Trust completed installs; deleting
       the seal requests a full check, as does a reported game-data error. */
    if(!result && !verified_install && seal_matches(NULL)){
        if(fclose(f))return failure(r,PORTABLE_ASSETS_IO,MANIFEST_NAME);
        assets_ready=1;return 0;
    }
    /* jgr_install_run has already hashed every output and checked every
       published size/type before returning success. Check its canonical
       manifest here, then commit the receipt without another 1,904 stats.
       The metadata word is diagnostic only; normal boots trust the receipt. */
    if(!result && !verified_install) {
        r->full_verification=1;
        char *read_buffer=malloc(VERIFY_READ_BYTES);
        result=verify_manifest(f,r,&metadata,progress,checked,read_buffer);
        free(read_buffer);
    }
    if(!result && setup_exit_requested)result=failure(r,PORTABLE_ASSETS_CANCELLED,NULL);
    if(!result) {
        r->cache_written=(unsigned)seal_write(metadata);
        if(!r->cache_written)result=failure(r,PORTABLE_ASSETS_IO,SEAL_NAME);
    }
    if(fclose(f) && !result)result=failure(r,PORTABLE_ASSETS_IO,MANIFEST_NAME);
    if(!result)assets_ready=1;
    return result;
}
int portable_assets_init(PortableAssetsResult *r,
                        void (*progress)(unsigned,unsigned,const char *))
{return assets_init(r,progress,0,NULL);}
int portable_assets_finish_install(PortableAssetsResult *r,
                                   void (*progress)(unsigned,unsigned,const char *))
{return assets_init(r,progress,1,NULL);}
const char *portable_assets_error(int status)
{
    switch(status) {
    case PORTABLE_ASSETS_OK:return "Assets ready";
    case PORTABLE_ASSETS_MISSING_MANIFEST:return "Assets have not been installed";
    case PORTABLE_ASSETS_INVALID_MANIFEST:return "Asset manifest is damaged";
    case PORTABLE_ASSETS_VERSION:return "Asset format version does not match this build";
    case PORTABLE_ASSETS_IDENTITY:return "Asset package does not match this build";
    case PORTABLE_ASSETS_MISSING_FILE:return "An installed asset is missing";
    case PORTABLE_ASSETS_SIZE:return "An installed asset has the wrong size";
    case PORTABLE_ASSETS_CHECKSUM:return "An installed asset failed verification";
    case PORTABLE_ASSETS_PATH:return "The application path is invalid or too long";
    case PORTABLE_ASSETS_CANCELLED:return "Setup cancelled";
    default:return "Memory Stick access failed";
    }
}
#ifdef __PSP__
/* Setup draws the SDK font, plain rectangles and the project's wordmark over
   optional local artwork. Normal startup uses the separately prepared
   original warning without overlays. Neither of those two pictures is
   embedded in the executable or requires disc access during boot; the
   wordmark is the project's own lettering and is spelled out below. */
#define SETUP_WIDTH 480
#define SETUP_HEIGHT GFX_BUFFER_HEIGHT
#define SETUP_STRIDE GFX_BUFFER_WIDTH
#define SETUP_BACKGROUND "data/setup/background.jbg"
#define STARTUP_WARNING "data/setup/startup-warning.jbg"
#define SETUP_BACKGROUND_BYTES (SETUP_WIDTH*SETUP_HEIGHT*2u)
#ifndef JGR_PORTABLE_SCREEN_VRAM
#define JGR_PORTABLE_SCREEN_VRAM ((volatile uint32_t *)0x44000000u)
#endif
#ifndef JGR_PORTABLE_SCREEN_ALLOC
#define JGR_PORTABLE_SCREEN_ALLOC malloc
#define JGR_PORTABLE_SCREEN_FREE free
#endif
/* One panel holds everything that changes. The SDK glyphs are 5 pixels wide,
   so text advances 6 and 69 columns fit between the panel's margins. */
enum {
    PANEL_LEFT=16,PANEL_TOP=52,PANEL_RIGHT=464,PANEL_BOTTOM=260,
    TEXT_LEFT=32,TEXT_RIGHT=448,TEXT_PITCH=6,TEXT_COLUMNS=(TEXT_RIGHT-TEXT_LEFT)/TEXT_PITCH,
    STAGE_TOP=62,STAGE_PITCH=140,STAGE_WIDTH=136,
    /* Builds without the stage strip of device setup centre the rows instead. */
    ROW_TOP=JGR_DEVICE_SETUP?88:80,
    BAR_TOP=ROW_TOP+92,BAR_BOTTOM=BAR_TOP+16,BAR_WIDTH=TEXT_RIGHT-TEXT_LEFT,
    RULE_TOP=232,BEAT_LEFT=326,BEAT_TOP=237,BEAT_BOTTOM=249,
    PANEL_DROP=4,BAND_SHIFT=7
};
/* The colours of the game's cover: its purple field, the yellow and the
   greens of the logo, the amber and orange of the skater, cream, and the
   near-black of the outlines. Text that matters less takes a tint of the
   purple. 0xAABBGGRR, as the 8888 setup framebuffer stores it. */
#define INK_CREAM 0xffbdecf5u
#define INK_SOFT 0xffeab4c8u
#define INK_DIM 0xffd07a9au
#define INK_YELLOW 0xff0ddfecu
#define INK_AMBER 0xff199ff1u
#define INK_GREEN 0xff37d84du
#define INK_LIME 0xff35c8a6u
#define INK_HOT 0xff0c69f6u
#define INK_BLACK 0xff000000u
#define BACKDROP 0xff9a2560u
#define BACKDROP_BAND 0xffa82b6au
#define PANEL_SHADOW 0xff340f20u
#define PANEL_FILL 0xff240b16u
#define PANEL_EDGE 0xffbf3d7du
#define BAR_TRACK 0xff802150u
/* Lines whose text changes while setup runs, and where each one sits. */
enum {ROW_TITLE,ROW_NOTE,ROW_NOTE2,ROW_PHASE,ROW_LABEL,ROW_COUNT,ROW_SHARE,ROW_STATUS,ROW_CLOCK,ROWS};
static const struct {short x,y;unsigned char columns,scale;} screen_rows[ROWS]={
    {TEXT_LEFT,ROW_TOP,TEXT_COLUMNS,1},{TEXT_LEFT,ROW_TOP+12,TEXT_COLUMNS,1},{TEXT_LEFT,ROW_TOP+24,TEXT_COLUMNS,1},
    {TEXT_LEFT,ROW_TOP+44,TEXT_COLUMNS/2,2},{TEXT_LEFT,ROW_TOP+68,TEXT_COLUMNS,1},
    {TEXT_LEFT,BAR_BOTTOM+8,TEXT_COLUMNS-31,1},{TEXT_RIGHT-31*TEXT_PITCH,BAR_BOTTOM+8,31,1},
    {TEXT_LEFT,242,46,1},{TEXT_RIGHT-16*TEXT_PITCH,242,16,1}};
extern unsigned char msx[]; /* libpspdebug's 8x8 font */
static uint16_t *screen_background;
static volatile unsigned screen_active;
static int screen_startup_pending;
static const PortableAssetsResult *screen_asset_result;
static uint64_t screen_started;
static unsigned screen_tick,screen_log_tick;
static char screen_log_phase[80];
/* What each row shows now, so that a redraw stores only the cells that differ.
   ROW_CLOCK and the beat meter belong to the callback thread while setup is
   active; the setup thread owns every other pixel and resets these only
   while the callback thread is idle. The count, the share and the bar change
   hands during a conversion: see screen_live. */
static char screen_shown[ROWS][TEXT_COLUMNS];
static uint32_t screen_ink[ROWS];
static int screen_bar_fill,screen_stage_shown,screen_advice_top;
static uint32_t screen_bar_color;
static unsigned screen_clock_shown,screen_beat_shown,screen_reports_seen;
static volatile unsigned screen_reports;
/* A conversion as it was last reported, so that the callback thread can keep
   the count, the bar and the share moving until the next report: see
   screen_live_draw. The setup thread fills this in and draws these rows
   itself only while `on` is clear. The callback thread has the higher
   priority and never waits while it draws, so it runs between two of the
   setup thread's instructions: it finds all of a report here or none. */
static struct {
    volatile unsigned on;
    unsigned files,total,copied_files,drawn_files;
    const volatile unsigned *copier;
    const char *unit;
} screen_live;
static void screen_live_draw(int all);
static unsigned screen_elapsed(void)
{return (unsigned)((sceKernelGetSystemTimeWide()-screen_started)/1000000u);}
static void screen_log(const char *phase,const char *file,unsigned current,unsigned total,int force)
{
#if JGR_RUNTIME_REPORTS
    unsigned now=sceKernelGetSystemTimeLow();
    if(!force && !strcmp(screen_log_phase,phase) && now-screen_log_tick<15000000u)return;
    screen_log_tick=now;snprintf(screen_log_phase,sizeof screen_log_phase,"%s",phase);
    FILE *log=fopen("data/log/setup.log","a");
    if(log){fprintf(log,"SETUP_PHASE elapsed=%u phase=%s current=%u total=%u file=%s\n",
        screen_elapsed(),phase,current,total,file?file:"");fclose(log);}
#else
    (void)file;(void)current;(void)total;
    if(force)snprintf(screen_log_phase,sizeof screen_log_phase,"%s",phase);
#endif
}
static unsigned screen_word(const unsigned char *p)
{return (unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
static void screen_background_free(void)
{
    screen_active=0;
    screen_asset_result=NULL;
    JGR_PORTABLE_SCREEN_FREE(screen_background);
    screen_background=NULL;
}
static void screen_background_load_path(const char *path)
{
    unsigned char header[24];uint16_t *pixels=NULL;
    screen_background_free();
    FILE *file=fopen(path,"rb");
    if(!file)return;
    if(fread(header,1,sizeof header,file)!=sizeof header ||
       memcmp(header,"JGRBG01\0",8) || screen_word(header+8)!=SETUP_WIDTH ||
       screen_word(header+12)!=SETUP_HEIGHT ||
       screen_word(header+16)!=SETUP_BACKGROUND_BYTES)goto done;
    pixels=JGR_PORTABLE_SCREEN_ALLOC(SETUP_BACKGROUND_BYTES);
    if(!pixels)goto done;
    if(fread(pixels,1,SETUP_BACKGROUND_BYTES,file)!=SETUP_BACKGROUND_BYTES ||
       fgetc(file)!=EOF || ferror(file) ||
       (crc_update(0xffffffffu,pixels,SETUP_BACKGROUND_BYTES)^0xffffffffu)!=screen_word(header+20))goto done;
    screen_background=pixels;pixels=NULL;
done:
    JGR_PORTABLE_SCREEN_FREE(pixels);
    fclose(file);
}
static void screen_background_load(void)
{screen_background_load_path(SETUP_BACKGROUND);}
static uint32_t screen_background_pixel(uint16_t pixel)
{
    unsigned r=pixel&31,g=(pixel>>5)&63,b=pixel>>11;
    r=((r<<3)|(r>>2))*3/5;g=((g<<2)|(g>>4))*3/5;b=((b<<3)|(b>>2))*3/5;
    return 0xff000000u|(b<<16)|(g<<8)|r;
}
/* The colour behind everything drawn at one pixel. The panel shows artwork
   at a quarter of the surrounding brightness under a trace of the panel's
   own violet, so text keeps its contrast over any picture. Without artwork
   the panel is flat and the field around it is the cover's purple in two
   tones, banded on the slant of the heading's stripes. */
static uint32_t screen_backdrop(int x,int y,int panel)
{
    if(!screen_background)return panel?PANEL_FILL:((3*x+y)>>BAND_SHIFT)&1?BACKDROP_BAND:BACKDROP;
    uint32_t color=screen_background_pixel(screen_background[y*SETUP_WIDTH+x]);
    return panel?0xff000000u|(((color>>2)&0x3f3f3fu)+0x1c0812u):color;
}
static void screen_restore(int left,int top,int right,int bottom,int panel)
{
    for(int y=top;y<bottom;y++)for(int x=left;x<right;x++)
        JGR_PORTABLE_SCREEN_VRAM[y*SETUP_STRIDE+x]=screen_backdrop(x,y,panel);
}
static void screen_fill(int left,int top,int right,int bottom,uint32_t color)
{
    for(int y=top;y<bottom;y++)for(int x=left;x<right;x++)
        JGR_PORTABLE_SCREEN_VRAM[y*SETUP_STRIDE+x]=color;
}
/* The heading is the project's wordmark, reduced to the screen's pixels from
   its logo artwork: "JGR" in spiked capitals with "portable" beside it, each
   letter yellow inside a black and then a lime outline, so that it reads on
   any artwork. One character is one pixel: '.' leaves the backdrop, 'k' is
   black, 'g' lime and 'y' yellow. */
enum {LOGO_LEFT=16,LOGO_TOP=2,LOGO_WIDTH=202,LOGO_HEIGHT=48};
static const char screen_wordmark_rows[LOGO_HEIGHT][LOGO_WIDTH+1]={
"..............................gg..........................................................................................................................................................................",
"............................gggg..........................................................................................................................................................................",
"..........................gggkgg..........................................................................................................................................................................",
"........................gggkkkg...........................................................................................................................................................................",
"......................gggkkkkkg...........................................................................................................................................................................",
".....................ggkkkkkkgg.....................gggggggg..............................................................................................................................................",
"...................gggkkkkykkgg.................gg.ggkkkkgggggggg.........................................................................................................................................",
".................gggkkkkyyykkg...............gggggggkkkkkkkkkkkgggg.......................................................................................................................................",
"...............gggkkkkyyyykkkg............ggggkkgggkkkkyykkkkkkkkkg.......................................................................................................................................",
"..............ggkkkkyyyyyykkkg.........ggggkkkkkgkkkkyyyyyyyyykkkkgg......................................................................................................................................",
"............gggkkkkyyyyyyykkgg.......gggkkkkkkkgkkkkyyyyyyyyyyyykkkg......................................................................................................................................",
"..........gggkkkkyyyyyyyyykkgg....ggggkkkkkkykkkkkyyyyyyyyyyyyyyykkgg.....................................................................................................................................",
"..........ggkkkyyyyyyyyyyykkg..ggggkkkkkkyyyykkkkyyyyyyyyyyyyyyyykkkg.....................................................................................................................................",
"...........gkkkyyyyyyyyyykkkggggkkkkkkyyyyyykkkkyyyyyyyyyyyyyyyyyykkgg....................................................................................................................................",
"...........ggkkyyyyyyyyyykkgggkkkkkkyyyyyyyykkkyyyyyyyykkkkyyyyyyykkgg....................................................................................................................................",
"............gkkkyyyyyyyyykkkkkkkkyyyyyyyyyyykkkkyyyyyykkkkkyyyyyyykkkg....................................................................................................................................",
"............ggkkyyyyyyyyykkkkkkkyyyyyyyyyyykkkkkkyyyyykkkkkyyyyyyykkkgg...................................................................................................................................",
".............gkkyyyyyyyyykkkkkyyyyyyyyyyyyykkkkkkyyyyykkkkkyyyyyykkkgg....................................................................................................................................",
".............ggkkyyyyyyyykkkkkyyyyyyyykkkykkkkkkkyyyyykkyyyyyyyykkkgg.....................................................................................................................................",
".............ggkkkkyyyyyykkkkkyyyyykkkkkkkkkkkkkkyyyyyyyyyyyyyykkkgg......................................................................................................................................",
"..............gkkkkyyyyyykkkkyyyyykkkkkkkkkkkkkkyyyyyyyyyyyyyykkkgg.......................................................................................................................................",
"..............ggkkkyyyyyykkkkyyyyykkkkkkkkkkkkkkyyyyyyyyyykkkkkkkg........................................................................................................................................",
"..............ggkkkyyyyyykkkkyyyykkkkkkkkkkyyykkyyyyyyyyyyykkkkkgg........................................................................................................................................",
"...........ggggkkkkyyyyyyykkyyyyykkkkkkyyyyyyykyyyyyyyyyyyyykkkkkggg......................................................................................................................................",
"........ggggkkkkkkkyyyyyyykkyyyyykkkyyyyyyyyykkyyyyyykyyyyyyyykkkkkgg.....................................................................................................................................",
"......ggggkkkkkkkkkyyyyyyykkyyyyykkyyyyyyyyyykkyyyyyykkyyyyyyyyykkkkggg...................................................................................................................................",
"....gggkkkkkkyykkkkyyyyyyykkyyyykkkkkkkyyyyykkkyyyyyykkkyyyyyyyyykkkkggg..................................................................................................................................",
".ggggkkkkkkyyyykkkkyyyyyyykkyyyykkkkkkkyyyyykkyyyyyyykkkyyyyyyyyyyykkkkgg.................................................................................................................................",
".ggkkkkkyyyyyykkkkkyyyyyyykkyyyykkkkyyyyyyyykkyyyyyyykkkkyyyyyyyyyyykkkkggg...............................................................................................................................",
".ggkkkkyyyyyyykkkkkyyyyyyykkyyykkyyyyyyyyyykkkyyyyyyykkkkkyyyyyyyyyykkkkkkgg..............................................................................................................................",
".ggkkkkyyyyyyykkkkyyyyyyyykkyyyyyyyyyyyyyyykkyyyyyyyykkkkkkyyyyyyykkkkkkkkkgg........................................................gggggggggg.................ggggggggg........gggggggg.................",
"..ggkkkkyyyyyyykkyyyyyyyykkkyyyyyyyyyyyyyyykkyyyyyyyykkgkkkyyyyyyyykkkkkggggggg......................................................gkkkkkkkkg.................gkkkkkkkg........gkkkkkkg.................",
"...ggkkkyyyyyyyyyyyyyyyykkkkyyyyyyyyyyyyyykkkyyyyyyykkkggkkkyyyyyyyyykkkgggg.........................................................gkkyyyykkg.................gkkyyykkg.......ggkyyykkgg................",
"...ggkkkkyyyyyyyyyyyyyykkkkyyyyyyyyyyyyyyykkyyyyyykkkkkggkkkkyyyyyyyyykkkgg.......gggggggggggggggg.gggggggggggggggggggggggggggggggggggkkyyyykkgggggggggggggggggggkkyyyykgggggggggkkyyyykkgggggggggggggggg.",
"...ggkkkyyyyyyyyyyyyyykkkkkyyyyyyyyyykkkkykkyyyykkkkkkggggkkkyyyyyyyyyykkkgg.....ggkkkkkkkkkkkkkkgggkkkkkkkkkkkkkggkkkkkkkkkkkkkkkkkkkkyyyyykkkkggkkkkkkkkkkkkkggkkyyyykkkkkkkkggkkyyyykkgkkkkkkkkkkkkkkgg",
"...gkkkkyyyyyyyyyyyyykkkkkkyyyyyyyykkkkkkkkkyykkkkkgggg..ggkkkkyyyyyyyyykkkgg....gkkyyyyyyyyyyyykkgkkkyyyyyyyyyykkgkkyyyyyyyyyyyyykkkyyyyyyyyyykkkkyyyyyyyyyykkkkkyyyyyyyyyyyykkgkyyyyykkkkkyyyyyyyyyykkkg",
"..ggkkkyyyyyyyyyyyyykkkgkkyyyyyyykkkkkggkkkkkkkkkggg......gkkkkkkkyyyyyyyykkgg..ggkkyyyyyyyyyyyyykkkyyyyyyyyyyyyykkkkyyyyyyyyyyyyykkyyyyyyyyyyykkkyyyyyyyyyyyykkkkyyyyyyyyyyyyykkkyyyykkkkyyyyyyyyyyyyykkg",
"..gkkkkykkyyyyyyyyykkkggkkyyyykkkkkkggggkkkkkkkggg........ggkkkkkkkkyyyyyyykkgg.gkkyyyyyyyyyyyyyykkkyyyyyyyyyyyyykkkkyyyyyyyyyyyykkkyyyyyyyyyykkkkyyyyyyyyyyyykkkyyyyyyyyyyyyyykkkyyyykkkkyyyyyyyyyyyyyykg",
".ggkkkkkkkkyyyyyyykkkgggkkyykkkkkkggg..gkkkkkggg...........gggggkkkkkkkyyyyykkgggkkyyyyyykkkyyyyykkyyyyykkkkkyyyykkkyyyyykkkkkyyykkkkyyyykkkkkkkkkkyyyyyyyyyyykkkyyyyykkkkyyyyykkyyyykkkkyyyyyyyyyyyyyykkg",
".gkkkkkkkkkkkkyyykkkggggkkkkkkkgggg...ggkkkggg................gggggkkkkkyyyyykkgkkyyyyykkkkkyyyykkkyyyykkkkkyyyyykkkyyyykkggkkkkkkgkkyyyykkgggkkyyyyyyyyyyyyyykkyyyyykkkkkyyyykkkyyyykkkkyyyyyyyyyyyykkkgg",
"ggkkkkkkkkkkkkkkkkkgg.gkkkkkkggg......ggkggg...................gggkkkkkkyyyykkggkkyyyyyyyyyyyyyykkyyyyykkkkkyyyykkkyyyykkggggkkkggkkyyyyykkkkkkyyyyykkkkkyyyykkkyyyyyyyyyyyyyykkyyyyykkkyyyyykkkkkkkkkkgg.",
"ggkkkkgggggggkkkkkgg..gkkkkggg........gggg....................gggggkkkkkkkyyykgkkyyyyyyyyyyyyyykkkyyyyyyyyyyyyyykkkyyyykkg..ggggggkkyyyyyyyykkkyyyyyyyyyyyyyykkkyyyyyyyyyyyyykkkyyyykkgkyyyyyyyyyyyykkgg..",
"ggggggg....gggggkgg...gkkggg.....................................ggggggkkkkkkggkkyyyyyyyyyyyyyykkkkyyyyyyyyyyykkkkyyyyykgg.......gkyyyyyyyyykkkkyyyyyyyyyyyykkkyyyyyyyyyyyyyykkyyyyyykgkkyyyyyyyyyyykkg...",
"gggg...........ggg....gggg...........................................ggggggkkgkkyyyyykkkkkkkkkkkgkkkkkkkkkkkkkkkgkkkkkkkg........gkkkkkkkkkkkgkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkgkkkkkkkkkkkkkkkg...",
"..........................................................................ggggkkyyyykkkkkkkkkkkgggkkkkkkkkkkkkgggkkkkkkgg........gkkkkkkkkkkgggkkkkkkkkkkkkkkgkkkkkkkkkkkkkkkggkkkkkkkgggkkkkkkkkkkkkgg...",
".............................................................................gkyyyykkggggggggggg.gggggggggggggg.gggggggg.........gggggggggggg.ggggggggggggggggggggggggggggggggggggggggg.gggggggggggggg....",
".............................................................................gkkkkkkkg....................................................................................................................",
".............................................................................ggggggggg....................................................................................................................",
};
static void screen_wordmark(void)
{
    for(int y=0;y<LOGO_HEIGHT;y++)for(int x=0;x<LOGO_WIDTH;x++) {
        char ink=screen_wordmark_rows[y][x];
        if(ink!='.')JGR_PORTABLE_SCREEN_VRAM[(LOGO_TOP+y)*SETUP_STRIDE+LOGO_LEFT+x]=
            ink=='y'?INK_YELLOW:ink=='g'?INK_LIME:INK_BLACK;
    }
}
/* A character and what lies behind it in one pass: a line that changes never
   shows an emptied band first. */
static void screen_cell(int x,int y,unsigned char ch,int scale,uint32_t color,int panel)
{
    for(int row=0;row<8;row++) {
        unsigned bits=msx[ch*8+row];
        for(int sy=0;sy<scale;sy++)for(int col=0;col<TEXT_PITCH;col++)for(int sx=0;sx<scale;sx++) {
            int px=x+col*scale+sx,py=y+row*scale+sy;
            JGR_PORTABLE_SCREEN_VRAM[py*SETUP_STRIDE+px]=bits&(0x80u>>col)?color:screen_backdrop(px,py,panel);
        }
    }
}
/* Draws exactly `columns` cells, cutting longer text. With `shown`, the text
   those cells already hold, only cells whose character differs are stored.
   Only printable ASCII fits the 6-pixel advance; other bytes become '?'. */
static void screen_line(int x,int y,const char *text,int columns,int scale,uint32_t color,char *shown)
{
    for(int i=0;i<columns;i++,x+=TEXT_PITCH*scale) {
        char ch=*text?*text++:' ';
        if(ch<32 || ch>126)ch='?';
        if(shown && shown[i]==ch)continue;
        if(shown)shown[i]=ch;
        screen_cell(x,y,(unsigned char)ch,scale,color,1);
    }
}
static void screen_row(int row,const char *text,uint32_t color)
{
    /* A new colour repaints the characters already there, not the blanks. */
    if(screen_ink[row]!=color)for(int i=0;i<TEXT_COLUMNS;i++)if(screen_shown[row][i]!=' ')screen_shown[row][i]=0;
    screen_ink[row]=color;
    screen_line(screen_rows[row].x,screen_rows[row].y,text,screen_rows[row].columns,
                screen_rows[row].scale,color,screen_shown[row]);
}
/* Callback thread only: the clock, a meter that moves while the PSP is
   running and rises while the installer is reporting progress, and between
   two reports of a conversion its count, bar and share. Nothing is stored
   unless what it shows has changed; no file I/O, no formatted output on
   this thread's small stack. */
void portable_assets_setup_tick(void)
{
    static const unsigned char beats[8][5]={{2,5,3,4,1},{4,3,5,2,3},{3,1,4,5,2},{5,4,2,3,4},
                                            {1,3,5,2,5},{3,5,1,4,2},{4,2,3,1,5},{2,4,5,3,1}};
    if(!screen_active)return;
    unsigned seconds=screen_elapsed(),beat=sceKernelGetSystemTimeLow()/250000u;
    if(seconds!=screen_clock_shown) {
        char text[]="Elapsed 00:00:00";
        unsigned h=seconds/3600,m=seconds/60%60,s=seconds%60;
        text[8]=(char)('0'+h/10%10);text[9]=(char)('0'+h%10);text[11]=(char)('0'+m/10);
        text[12]=(char)('0'+m%10);text[14]=(char)('0'+s/10);text[15]=(char)('0'+s%10);
        screen_row(ROW_CLOCK,text,INK_SOFT);screen_clock_shown=seconds;
    }
    if(beat!=screen_beat_shown) {
        unsigned reports=screen_reports,busy=reports!=screen_reports_seen;
        for(int i=0;i<5;i++) {
            int level=beats[beat&7][i],top=BEAT_BOTTOM-(busy?level*2+2:level/2+1);
            for(int y=BEAT_TOP;y<BEAT_BOTTOM;y++)for(int x=BEAT_LEFT+i*4;x<BEAT_LEFT+i*4+3;x++)
                JGR_PORTABLE_SCREEN_VRAM[y*SETUP_STRIDE+x]=y<top?screen_backdrop(x,y,1):INK_GREEN;
        }
        screen_reports_seen=reports;screen_beat_shown=beat;
    }
    if(screen_live.on)screen_live_draw(0);
}
static const char *screen_content_label(const char *file)
{
    if(!file || !*file)return NULL;
    if(!strncmp(file,"adx/",4) || !strncmp(file,"sfx",3) ||
       strstr(file,".adx") || strstr(file,".ADX"))return "Music and voices";
    if(!strncmp(file,"staffroute",10) || strstr(file,"_demo") ||
       !strcmp(file,"title_route.bin") || strstr(file,"_rival") || strstr(file,"_pose"))
        return "Demonstrations and credits";
    return "Graphics and level data";
}
/* Only the columns between the previous fill and the new one are stored. */
static void screen_bar(unsigned current,unsigned total,uint32_t color)
{
    int fill=total?(int)((uint64_t)(current<total?current:total)*BAR_WIDTH/total):0;
    int same=color==screen_bar_color && screen_bar_fill>=0;
    int from=!same?0:fill<screen_bar_fill?fill:screen_bar_fill;
    int to=screen_bar_fill<0?BAR_WIDTH:fill>screen_bar_fill?fill:screen_bar_fill;
    for(int y=BAR_TOP;y<BAR_BOTTOM;y++)for(int x=from;x<to;x++)
        JGR_PORTABLE_SCREEN_VRAM[y*SETUP_STRIDE+TEXT_LEFT+x]=x>=fill?BAR_TRACK:(x+y)&8?color:color-((color>>3)&0x1f1f1fu);
    screen_bar_fill=fill;screen_bar_color=color;
}
static char *screen_digits(char *out,unsigned value)
{
    char reversed[10];int n=0;
    do reversed[n++]=(char)('0'+value%10);while(value/=10);
    while(n)*out++=reversed[--n];
    return out;
}
static char *screen_text(char *out,const char *text)
{while(*text)*out++=*text++;return out;}
/* The count, the bar and the share of a conversion, all three of files:
   those last reported and those the audio copier has finished since, each
   of them written and checked. Nothing here is an estimate. Either thread,
   see screen_live; digits are placed by hand because the callback thread
   has no stack for formatted output. With `all`, the rows are stored even
   if this routine drew the same count last. */
static void screen_live_draw(int all)
{
    unsigned files=screen_live.files,total=screen_live.total;
    if(screen_live.copier) {
        unsigned copied=*screen_live.copier;
        if(copied>screen_live.copied_files)files+=copied-screen_live.copied_files;
    }
    if(files>total)files=total;
    if(!all && files==screen_live.drawn_files)return;
    screen_live.drawn_files=files;
    screen_bar(files,total,INK_YELLOW);
    char text[72],right[32],*end=screen_digits(text,files);
    end=screen_text(end," / ");end=screen_digits(end,total);*end++=' ';end=screen_text(end,screen_live.unit);*end=0;
    screen_row(ROW_COUNT,text,INK_CREAM);
    end=screen_digits(text,(unsigned)((uint64_t)files*100/total));end=screen_text(end,"% complete");
    memset(right,' ',31);memcpy(right+31-(end-text),text,(size_t)(end-text));right[31]=0;
    screen_row(ROW_SHARE,right,INK_SOFT);
}
/* Right-aligned beside the count. */
static void screen_share(const char *text)
{
    char right[32];
    snprintf(right,sizeof right,"%31.31s",text);
    screen_row(ROW_SHARE,right,INK_SOFT);
}
static void screen_heading(const char *title,const char *note,const char *note2)
{
    screen_row(ROW_TITLE,title,INK_YELLOW);
    screen_row(ROW_NOTE,note,INK_SOFT);screen_row(ROW_NOTE2,note2,INK_SOFT);
}
#if JGR_DEVICE_SETUP
/* Check, convert, finish: where the whole installation stands. The steps
   are not equal in length and promise no time. */
static void screen_stage(int stage)
{
    static const char *const names[]={"1 CHECK","2 CONVERT","3 FINISH"};
    if(stage==screen_stage_shown)return;
    screen_stage_shown=stage;
    for(int i=0;i<3;i++) {
        int x=TEXT_LEFT+i*STAGE_PITCH;
        uint32_t color=i<stage?INK_GREEN:i==stage?INK_YELLOW:INK_DIM;
        screen_line(x,STAGE_TOP,names[i],STAGE_WIDTH/TEXT_PITCH,1,color,NULL);
        screen_fill(x,STAGE_TOP+11,x+STAGE_WIDTH,STAGE_TOP+15,i<=stage?color:BAR_TRACK);
    }
}
#else
#define screen_stage(stage) ((void)0)
#endif
static void screen_operation(const char *phase,const char *file,unsigned current,unsigned total,
                             const char *unit,const char *label,int preparing_assets)
{
    unsigned now=sceKernelGetSystemTimeLow();
    int changed=strcmp(screen_log_phase,phase)!=0;
    screen_log(phase,file,current,total,changed);
    screen_reports++;
    if(!changed && now-screen_tick<250000u && (!total || current!=total))return;
    screen_tick=now;
    char text[72];unsigned pct=total?(unsigned)((uint64_t)current*100/total):0;
    screen_row(ROW_PHASE,phase,INK_CREAM);
    /* What kind of data is in hand, where the step knows. Names of files are
       for the setup log and the error page, not for this screen. */
    screen_row(ROW_LABEL,label?label:"",INK_SOFT);
    /* A conversion's count, bar and share are drawn here as the callback
       thread draws them until the next report. */
    if(total && preparing_assets){screen_live_draw(1);return;}
    if(total)snprintf(text,sizeof text,"%u / %u %s",current,total,unit);
    else snprintf(text,sizeof text,"Working...");
    screen_row(ROW_COUNT,text,INK_CREAM);screen_bar(current,total,INK_YELLOW);
    if(total)snprintf(text,sizeof text,"%u%% of %s",pct,unit);
    else snprintf(text,sizeof text,"This step has no time estimate.");
    screen_share(text);
}
/* Paints the whole screen once; afterwards only rows, the bar and the
   stage strip change. `accent` marks the panel: yellow at work, orange on error. */
static void screen_begin(uint32_t accent)
{
    static const uint32_t stripes[]={INK_GREEN,INK_YELLOW,INK_AMBER};
    pspDebugScreenInit();
    pspDebugScreenEnableBackColor(0);
    screen_restore(0,0,SETUP_WIDTH,PANEL_TOP,0);screen_restore(0,PANEL_BOTTOM,SETUP_WIDTH,SETUP_HEIGHT,0);
    screen_restore(0,PANEL_TOP,PANEL_LEFT,PANEL_BOTTOM,0);screen_restore(PANEL_RIGHT,PANEL_TOP,SETUP_WIDTH,PANEL_BOTTOM,0);
    screen_restore(PANEL_LEFT,PANEL_TOP,PANEL_RIGHT,PANEL_BOTTOM,1);
    /* The panel throws a hard shadow to its right and below. */
    if(!screen_background) {
        screen_fill(PANEL_RIGHT,PANEL_TOP+PANEL_DROP,PANEL_RIGHT+PANEL_DROP,PANEL_BOTTOM+PANEL_DROP,PANEL_SHADOW);
        screen_fill(PANEL_LEFT+PANEL_DROP,PANEL_BOTTOM,PANEL_RIGHT,PANEL_BOTTOM+PANEL_DROP,PANEL_SHADOW);
    }
    screen_fill(PANEL_LEFT,PANEL_TOP,PANEL_RIGHT,PANEL_TOP+3,accent);
    screen_fill(PANEL_LEFT,PANEL_BOTTOM-1,PANEL_RIGHT,PANEL_BOTTOM,PANEL_EDGE);
    screen_fill(PANEL_LEFT,PANEL_TOP+3,PANEL_LEFT+1,PANEL_BOTTOM,PANEL_EDGE);
    screen_fill(PANEL_RIGHT-1,PANEL_TOP+3,PANEL_RIGHT,PANEL_BOTTOM,PANEL_EDGE);
    screen_fill(TEXT_LEFT,RULE_TOP,TEXT_RIGHT,RULE_TOP+1,PANEL_EDGE);
    screen_wordmark();
    /* Three slanted stripes balance the heading: their dark rims first. */
    for(int i=0;i<6;i++)for(int rim=i<3?2:0,y=14-rim;y<42+rim;y++) {
        int x=PANEL_RIGHT-46+i%3*14+(42-y)/3;
        screen_fill(x-rim,y,x+9+rim,y+1,i<3?INK_BLACK:stripes[i-3]);
    }
    memset(screen_shown,' ',sizeof screen_shown);memset(screen_ink,0,sizeof screen_ink);
    screen_bar_fill=screen_stage_shown=-1;screen_clock_shown=screen_beat_shown=~0u;
    screen_live.on=0;
}
void portable_assets_show_startup(void)
{
    screen_background_load_path(STARTUP_WARNING);
    /* Publish into GU's initial FRONT buffer, in its actual pixel format.
       The setup debug UI is 8888 at offset zero; displaying those bytes as
       5650 at GU's smaller front offset enlarged and recoloured the image.
       The first game frame renders into offset zero without touching this
       picture, and only replaces it once the normal completed-frame swap runs. */
    volatile unsigned char *front=(volatile unsigned char *)JGR_PORTABLE_SCREEN_VRAM+GFX_DISPLAY_OFFSET;
    for(int y=0;y<SETUP_HEIGHT;y++)for(int x=0;x<SETUP_WIDTH;x++) {
        unsigned p=screen_background ? screen_background[y*SETUP_WIDTH+x]:0;
#if JGR_COLOR_16BIT
        ((volatile uint16_t *)front)[y*SETUP_STRIDE+x]=(uint16_t)p;
#else
        unsigned r=p&31,g=(p>>5)&63,b=p>>11;
        r=(r<<3)|(r>>2);g=(g<<2)|(g>>4);b=(b<<3)|(b>>2);
        ((volatile uint32_t *)front)[y*SETUP_STRIDE+x]=0xff000000u|(b<<16)|(g<<8)|r;
#endif
    }
    sceDisplaySetMode(0,SETUP_WIDTH,SETUP_HEIGHT);
    sceDisplaySetFrameBuf((const void *)front,SETUP_STRIDE,
        JGR_COLOR_16BIT ? PSP_DISPLAY_PIXEL_FORMAT_565:PSP_DISPLAY_PIXEL_FORMAT_8888,
        PSP_DISPLAY_SETBUF_NEXTVSYNC);
    screen_startup_pending=1;
    /* No heading, countdown or minimum display time. The image is in VRAM;
       keep no allocation or callback ownership during table loading. */
    screen_background_free();
}
static void screen_progress(unsigned current,unsigned total,const char *name)
{
    setup_power_tick();
    screen_operation(screen_asset_result && !screen_asset_result->full_verification?
        "Checking installed file sizes":"Verifying installed assets",name,current,total,"files",
        screen_content_label(name),0);
}
#if JGR_BUNDLED_RUNTIME
static void screen_bundle_progress(unsigned current,unsigned total,const char *name,void *user)
{
    (void)user;setup_power_tick();
    const char *phase=name && (!strncmp(name,"Extracting",10) || !strncmp(name,"Verifying extracted",19))?
        "Preparing application":"Checking application";
    screen_operation(phase,name,(current+1023)/1024,(total+1023)/1024,"KB",NULL,0);
}
#endif
/* Breaks at spaces; a word longer than the line is cut at the margin, and
   text beyond the last permitted line ends in "...". Returns the next y. */
static int screen_wrap(int y,const char *text,int lines,uint32_t color)
{
    char line[TEXT_COLUMNS+1];
    while(lines-- && *text) {
        int length=(int)strlen(text),take=length;
        if(length>TEXT_COLUMNS) {
            take=TEXT_COLUMNS;
            while(take && text[take]!=' ')take--;
            if(!take)take=TEXT_COLUMNS;
        }
        memcpy(line,text,(size_t)take);line[take]=0;
        if(!lines && take<length)memcpy(line+(take>TEXT_COLUMNS-3?TEXT_COLUMNS-3:take),"...",4);
        screen_line(TEXT_LEFT,y,line,TEXT_COLUMNS,1,color,NULL);
        for(text+=take;*text==' ';text++){}
        y+=12;
    }
    return y;
}
/* Four lines of advice close the error page; a caller may replace any. */
static void screen_advice(int slot,const char *text)
{screen_line(TEXT_LEFT,screen_advice_top+slot*12+(slot>1)*4,text,TEXT_COLUMNS,1,INK_SOFT,NULL);}
static void screen_error(const char *message)
{
    char file[TEXT_COLUMNS+1];size_t length=strlen(setup_error.file);
    screen_active=0;
    screen_begin(INK_HOT);
    screen_line(TEXT_LEFT,64,"ASSET SETUP REQUIRED",TEXT_COLUMNS/2,2,INK_HOT,NULL);
    int y=screen_wrap(88,message,2,INK_CREAM);
    /* The recorded cause and file, where the failing step supplied them. */
    if(setup_error.detail[0] && strcmp(setup_error.detail,message))y=screen_wrap(y+4,setup_error.detail,3,INK_SOFT);
    if(length) {
        snprintf(file,sizeof file,"File: %s%s",length>63?"...":"",setup_error.file+(length>63?length-60:0));
        y=screen_wrap(y,file,1,INK_DIM);
    }
    screen_advice_top=screen_wrap(y+4,"Details saved in the setup log.",1,INK_SOFT)+4;
#if JGR_DEVICE_SETUP
    screen_advice(0,"Place your supported GDI and its tracks");
    screen_advice(1,"in the same folder as EBOOT.PBP.");
    screen_advice(2,"Completed setup files are retained.");
    screen_advice(3,"Restart to continue asset preparation.");
#elif JGR_BUNDLED_RUNTIME
    screen_advice(0,"Start EBOOT.PBP to check and repair");
    screen_advice(1,"the installed game data automatically.");
    screen_advice(2,"Completed setup files are retained.");
    screen_advice(3,"Your save files are kept separately.");
#else
    screen_advice(0,"Prepare assets on your computer using");
    screen_advice(1,"your own compatible game disc.");
    screen_advice(2,"Copy data/assets beside EBOOT.PBP.");
    screen_advice(3,"See the portable setup README.");
#endif
    screen_row(ROW_STATUS,"Press START to return to the XMB.",INK_CREAM);
}
#if JGR_DEVICE_SETUP
#if JGR_RUNTIME_REPORTS
static void screen_worker_log(const JgrInstallResult *r,int force)
{
    static unsigned tick;
    unsigned now=sceKernelGetSystemTimeLow();
    if(!force && now-tick<15000000u)return;
    FILE *log=fopen("data/log/setup.log","a");
    if(log){
        unsigned elapsed=screen_elapsed();
        if(r)fprintf(log,"SETUP_PIPELINE elapsed=%u queued=%u published=%u overlapped_jobs=%u drain_us=%llu\n",
            elapsed,r->pipeline.queued,r->pipeline.published,r->pipeline.overlapped_jobs,
            (unsigned long long)r->pipeline.drain_us);
        JgrModelsStats models;jgr_models_stats(&models);
        fprintf(log,"SETUP_MODELS elapsed=%u jobs=%u rows=%u textures=%u hits=%u total_us=%llu geometry_us=%llu finish_us=%llu pack_us=%llu texture_us=%llu prepare_us=%llu wait_us=%llu cpu_texture_us=%llu scratch_peak=%llu spills=%u opens=%u\n",
            elapsed,models.jobs,models.rows,models.textures,models.cache_hits,
            (unsigned long long)models.total_us,(unsigned long long)models.geometry_us,
            (unsigned long long)models.finish_us,(unsigned long long)models.pack_us,
            (unsigned long long)models.texture_us,(unsigned long long)models.prepare_us,
            (unsigned long long)models.wait_us,(unsigned long long)models.cpu_texture_us,
            (unsigned long long)models.scratch_peak,models.spills,models.opens);
        JgrStageStats city;jgr_stage_stats(&city);
        fprintf(log,"SETUP_CITY elapsed=%u jobs=%u completed=%u failed=%u builds=%u active=%u stage=%u kind=%u phase=%u current_us=%llu total_us=%llu input_us=%llu geometry_us=%llu texture_us=%llu assembly_us=%llu postprocess_us=%llu objects=%llu batches=%llu vertices=%llu triangles=%llu textures=%llu output_bytes=%llu\n",
            elapsed,city.jobs,city.completed,city.failed,city.builds,city.active,city.stage,city.kind,city.phase,
            (unsigned long long)city.current_us,(unsigned long long)city.total_us,
            (unsigned long long)city.input_us,(unsigned long long)city.geometry_us,
            (unsigned long long)city.texture_us,(unsigned long long)city.assembly_us,
            (unsigned long long)city.postprocess_us,(unsigned long long)city.objects,
            (unsigned long long)city.batches,(unsigned long long)city.vertices,
            (unsigned long long)city.triangles,(unsigned long long)city.textures,
            (unsigned long long)city.output_bytes);
        JgrReplayStats replay;jgr_replay_stats(&replay);
        fprintf(log,"SETUP_REPLAY elapsed=%u requests=%u outputs=%u reused_outputs=%u jobs=%u native=%u interpreted=%u failed=%u active=%u job=%u state=%u backend=%u family=%u active_us=%llu state_us=%llu total_us=%llu tables_us=%llu bootstrap_us=%llu setup_us=%llu generation_us=%llu packing_us=%llu copy_us=%llu output_bytes=%llu demo_jobs=%u credits_jobs=%u opponent_jobs=%u title_jobs=%u demo_us=%llu credits_us=%llu opponent_us=%llu title_us=%llu file=%s\n",
            elapsed,replay.output_requests,replay.outputs,replay.reused_outputs,replay.jobs,
            replay.native_jobs,replay.interpreted_jobs,replay.failures,replay.active,replay.job_index,
            replay.state,replay.backend,replay.family,(unsigned long long)replay.active_us,
            (unsigned long long)replay.state_us,(unsigned long long)replay.total_us,
            (unsigned long long)replay.tables_us,(unsigned long long)replay.bootstrap_us,
            (unsigned long long)replay.setup_us,(unsigned long long)replay.generation_us,
            (unsigned long long)replay.packing_us,(unsigned long long)replay.copy_us,
            (unsigned long long)replay.output_bytes,replay.family_jobs[JGR_REPLAY_DEMO],
            replay.family_jobs[JGR_REPLAY_CREDITS],replay.family_jobs[JGR_REPLAY_OPPONENT],
            replay.family_jobs[JGR_REPLAY_TITLE],(unsigned long long)replay.family_us[JGR_REPLAY_DEMO],
            (unsigned long long)replay.family_us[JGR_REPLAY_CREDITS],
            (unsigned long long)replay.family_us[JGR_REPLAY_OPPONENT],
            (unsigned long long)replay.family_us[JGR_REPLAY_TITLE],replay.output);
        JgrInstallWorkStats work;jgr_install_work_stats(&work);
        for(unsigned i=0;i<2;i++){
            const JgrInstallWorkGroup *w=i?&work.replay:&work.city;
            fprintf(log,"SETUP_WORK elapsed=%u family=%s started=%u completed=%u failed=%u convert_us=%llu flush_us=%llu verify_us=%llu publish_us=%llu bytes=%llu\n",
                elapsed,i?"replay":"city",w->started,w->completed,w->failed,
                (unsigned long long)w->convert_us,(unsigned long long)w->flush_us,
                (unsigned long long)w->verify_us,(unsigned long long)w->publish_us,
                (unsigned long long)w->bytes);
        }
#if JGR_SETUP_ME
        JgrSetupMeStats m;jgr_setup_me_stats(&m);
        fprintf(log,"SETUP_ME elapsed=%u available=%u active=%u disabled=%u load_error=%d boot_status=%d jobs=%llu completed=%llu cancelled=%llu timeouts=%llu cache_us=%llu wait_us=%llu\n",
            elapsed,m.available,m.active,m.disabled,m.load_error,m.boot_status,
            (unsigned long long)m.jobs,(unsigned long long)m.completed,(unsigned long long)m.cancelled,
            (unsigned long long)m.timeouts,(unsigned long long)m.cache_us,(unsigned long long)m.wait_us);
#endif
        fclose(log);
    }
    tick=now;
}
static void screen_copy_log(const JgrInstallResult *r,int force)
{
    static uint64_t logged_bytes;
    static unsigned tick;
    const JgrInstallCopyStats *c=&r->copy;
    unsigned now=sceKernelGetSystemTimeLow();
    if(!c->chunks || (!force && (c->bytes==logged_bytes || now-tick<15000000u)))return;
    FILE *log=fopen("data/log/setup.log","a");
    if(log){
        fprintf(log,"SETUP_COPY elapsed=%u bytes=%llu files=%u chunks=%u bulk=%u max_chunk=%u read_us=%llu write_us=%llu hash_us=%llu callback_us=%llu publish_us=%llu\n",
            screen_elapsed(),(unsigned long long)c->bytes,c->files,c->chunks,c->bulk_chunks,c->max_chunk,
            (unsigned long long)c->read_us,(unsigned long long)c->write_us,
            (unsigned long long)c->hash_us,(unsigned long long)c->callback_us,
            (unsigned long long)c->publish_us);
        fclose(log);
    }
    logged_bytes=c->bytes;tick=now;
}
#else
#define screen_worker_log(...) ((void)0)
#define screen_copy_log(...) ((void)0)
#endif
/* Setup thread, with screen_live.on clear: what the installer reports now. */
static void screen_live_report(const JgrInstallResult *r,const char *unit)
{
    screen_live.unit=unit;screen_live.files=r->phase_current;screen_live.total=r->phase_total;
    screen_live.copier=r->copier;screen_live.copied_files=r->copier_files;
}
static int screen_install_progress(const JgrInstallResult *r,void *user)
{
    (void)user;
    /* From here until this report is drawn the rows are the setup thread's. */
    screen_live.on=0;
    setup_power_tick();
    screen_copy_log(r,0);
    screen_worker_log(r,0);
    if(setup_exit_requested)return 0;
    static const char *const phases[]={"Checking conversion instructions","Checking unfinished setup files",
        "Checking existing files","Checking free space","Verifying source disc",
        "Preparing game assets","Verifying prepared assets","Finishing installation","Installation complete"};
    const char *phase=r->phase<sizeof phases/sizeof *phases?phases[r->phase]:"Preparing game assets";
    int converting=r->phase==JGR_INSTALL_PHASE_CONVERT;
    if(converting && setup_beta1_upgrade)phase="Updating game assets";
    const char *label=(converting || r->phase==JGR_INSTALL_PHASE_SCAN ||
                      r->phase==JGR_INSTALL_PHASE_VERIFY)?screen_content_label(r->file):NULL;
    screen_stage(r->phase<JGR_INSTALL_PHASE_CONVERT?0:converting?1:2);
    const char *unit=converting?(setup_beta1_upgrade?"files updated":"files prepared"):"files checked";
    if(converting)screen_live_report(r,unit);
    screen_operation(phase,r->file,r->phase_current,r->phase_total,unit,label,converting);
    screen_live.on=converting && r->phase_total;
    return 1;
}
static void screen_install_error(int status)
{
    screen_error(jgr_install_error(status));
    if(status==JGR_INSTALL_DISC)return;
    if(status==JGR_INSTALL_SPACE) {
        screen_advice(0,"Free up space on your Memory Stick,");
        screen_advice(1,"then restart to continue setup.");
    } else if(status==JGR_INSTALL_PLAN || status==JGR_INSTALL_INCOMPLETE) {
        screen_advice(0,"Replace EBOOT.PBP with the latest build,");
        screen_advice(1,"then restart to continue setup.");
    } else if(status==JGR_INSTALL_CHECKSUM) {
        screen_advice(0,"Check your disc image and Memory Stick,");
        screen_advice(1,"then restart to retry setup.");
    } else {
        screen_advice(0,"Check your Memory Stick and restart.");
        screen_advice(1,"If setup fails again, share the setup log.");
    }
}
#endif
#endif
void portable_assets_data_error(void)
{
    assets_ready=0;
    int invalidate_failed=seal_invalidate()<0;
#ifdef __PSP__
    screen_background_load();
    screen_error("Generated game data is invalid");
    if(invalidate_failed){
        screen_advice(0,"Could not reset asset verification.");
        screen_advice(1,"Delete data/cache/assets.checked");
        screen_advice(2,"then restart to check and repair.");
        screen_advice(3,"");
    }
    screen_background_free();
#else
    (void)invalidate_failed;
#endif
}
int portable_assets_bootstrap(void)
{
    PortableAssetsResult result;
    memset(&setup_error,0,sizeof setup_error);
    setup_beta1_upgrade=0;
    /* Completed installs enter the game before touching the setup display,
       manifest, asset inventory, or setup log. The receipt already identifies
       the verified pack; removing it requests the full check below. */
    assets_ready=0;app_root_length=0;
#ifdef __PSP__
    save_root_length=0;
    int restore_startup=screen_startup_pending;screen_startup_pending=0;
#endif
    if(setup_exit_requested)return PORTABLE_ASSETS_CANCELLED;
    if(getcwd(app_root,sizeof app_root)){
        app_root_length=(unsigned)strlen(app_root);
        while(app_root_length>1 && app_root[app_root_length-1]=='/')app_root[--app_root_length]=0;
#ifdef __PSP__
        save_root_init();
#endif
    }
    if(app_root_length && seal_matches(NULL)){
#if JGR_BUNDLED_RUNTIME
        PortableBundleResult bundle;
        int bundle_status=portable_bundle_try_cached(app_root,&bundle);
        /* Updating EBOOT may require new project executables. Prepare these
           silently once; this never examines or regenerates game assets. */
        if(bundle_status<0 && !setup_exit_requested)
            bundle_status=portable_bundle_prepare(app_root,&bundle);
        if(setup_exit_requested)return PORTABLE_ASSETS_CANCELLED;
        if(bundle_status<0){
            setup_bundle_error(bundle_status);
#ifdef __PSP__
            FILE *log=fopen("data/log/setup.log","a");
            if(log){fprintf(log,"APPLICATION status=%d detail=%s\n",bundle_status,
                            portable_bundle_error(bundle_status));fclose(log);}
            screen_background_load();
            screen_error("The application could not be prepared");
            screen_advice(0,"Replace EBOOT.PBP with the latest build,");
            screen_advice(1,"then restart to continue setup.");
            screen_background_free();
#endif
            return PORTABLE_ASSETS_IO;
        }
#endif
        if(setup_exit_requested)return PORTABLE_ASSETS_CANCELLED;
        assets_ready=1;return 0;
    }
#ifdef __PSP__
    screen_background_load();
    screen_begin(INK_YELLOW);
    screen_started=sceKernelGetSystemTimeWide();screen_tick=screen_log_tick=0;screen_log_phase[0]=0;
    screen_active=1;
    screen_stage(0);
    screen_heading("Checking your installed game data","Setup time depends on the current step.","");
    screen_row(ROW_PHASE,"Checking installed assets",INK_CREAM);
    screen_bar(0,1,INK_YELLOW);
    screen_share("0%");
    screen_row(ROW_STATUS,"Keep the Memory Stick inserted.",INK_AMBER);
    screen_asset_result=&result;
#if JGR_DEVICE_SETUP
    JgrInstallPrefix checked;
    int status=assets_init(&result,screen_progress,0,&checked);
#else
    int status=portable_assets_init(&result,screen_progress);
#endif
    screen_log("Installed asset check complete",result.file,0,0,1);
    if(setup_exit_requested){screen_background_free();return PORTABLE_ASSETS_CANCELLED;}
#if JGR_BUNDLED_RUNTIME
    /* Helper extraction reads EBOOT, never the source disc. Do not invoke the
       disc installer at all when the generated pack has passed validation. */
    PortableBundleResult bundle;
    int bundle_status=portable_bundle_prepare_progress(app_root,&bundle,screen_bundle_progress,NULL);
    if(bundle_status<0) {
        setup_bundle_error(bundle_status);
        screen_log(portable_bundle_error(bundle_status),"EBOOT.PBP",0,0,1);
        screen_error("The application could not be prepared");
        screen_advice(0,"Replace EBOOT.PBP with the latest build,");
        screen_advice(1,"then restart to continue setup.");
        screen_background_free();return PORTABLE_ASSETS_IO;
    }
    if(setup_exit_requested){screen_background_free();return PORTABLE_ASSETS_CANCELLED;}
#endif
#if JGR_DEVICE_SETUP
#if JGR_SETUP_CRASH
    /* The verified bundle supplies the exception helper. Its reporter sleeps
       until a fault; conversion needs no extra polling or per-file I/O. */
    int crash_status=crash_init();
    FILE *crash_log=fopen("data/log/setup.log","a");
    if(crash_log){fprintf(crash_log,"SETUP_CRASH status=%d build=%s\n",crash_status,crash_build_id());fclose(crash_log);}
#endif
    if(status<0) {
        /* Never leave a trusted completion record behind while repair can
           replace files, even if power is lost before it finishes. */
        if(seal_invalidate()<0){
            jgr_setup_error_set(&setup_error,PORTABLE_ASSETS_IO,"Cannot restart asset verification",
                "Could not remove the previous verification record.",SEAL_NAME,
                "Check that the Memory Stick is writable. Remove only data/cache/assets.checked, "
                "then restart JGR to check and repair the game data.");
            screen_error("Could not reset asset verification");
            screen_background_free();return PORTABLE_ASSETS_IO;
        }
        char recipe[JGR_PORTABLE_PATH_MAX];JgrInstallResult installation;
        if(setup_beta1_upgrade){
            screen_heading("Updating game data for Beta2","Your existing files will be reused where possible.",
                           "Your saved progress will be kept.");
            screen_log("Beta1 to Beta2 upgrade",MANIFEST_NAME,0,0,1);
        } else screen_heading("Preparing game data","File progress is not a time estimate.","");
        int install_status=portable_bundle_path(PORTABLE_BUNDLE_RECIPE,recipe,sizeof recipe);
        if(!install_status){
#if JGR_SETUP_ME
            /* Only an already verified project helper may start the worker.
             * Unsupported firmware/emulators continue with CPU conversion. */
            char helper[PORTABLE_BUNDLE_PATH_MAX];
            if(!portable_bundle_path(PORTABLE_BUNDLE_ME,helper,sizeof helper))jgr_setup_me_init(helper);
            screen_worker_log(NULL,1);
#endif
            install_status=jgr_install_run_after_check(app_root,recipe,NULL,0,screen_install_progress,NULL,&installation,&checked);
            /* However it ended, the rows are the setup thread's again. */
            screen_live.on=0;
            screen_copy_log(&installation,1);
#if JGR_SETUP_ME
            /* Installer has drained its CPU worker. The ME transport must
             * physically fence and unload before any executable handoff. */
            if(!jgr_setup_me_shutdown()){
                jgr_setup_error_set(&setup_error,PORTABLE_ASSETS_IO,"Setup worker could not stop",
                    NULL,NULL,"Restart the PSP and retry. If this continues, use the matching "
                    "Prepare HTML on a computer and copy its generated data folder beside EBOOT.PBP.");
                screen_worker_log(&installation,1);
                screen_error("Waiting for the setup worker to stop");
                screen_background_free();return PORTABLE_ASSETS_IO;
            }
#endif
            screen_worker_log(&installation,1);
        }
        else {memset(&installation,0,sizeof installation);install_status=JGR_INSTALL_PLAN;}
        if(setup_exit_requested){screen_background_free();return PORTABLE_ASSETS_CANCELLED;}
        /* Every run leaves its outcome in the log: a failure with what the
         * card refused, and either way where the time went. */
        char log_path[JGR_PORTABLE_PATH_MAX];
        if(!app_path(log_path,"data/log/setup.log")){
            FILE *log=fopen(log_path,"a");
            if(log){
                if(install_status<0)fprintf(log,"SETUP status=%d file=%s detail=%s\n",install_status,installation.file,installation.detail);
                jgr_setup_report(log,install_status,&installation,screen_elapsed());fclose(log);
            }
        }
        if(install_status<0) {
            setup_install_error(install_status,&installation);
            screen_install_error(install_status);
            screen_background_free();return PORTABLE_ASSETS_IO;
        }
        screen_log("Conversion complete",NULL,installation.total,installation.total,1);
        status=portable_assets_finish_install(&result,screen_progress);
    }
#endif
    if(setup_exit_requested){screen_background_free();return PORTABLE_ASSETS_CANCELLED;}
    if(status<0){
        jgr_setup_error_set(&setup_error,status,portable_assets_error(status),NULL,result.file,
            "Restart JGR to check and repair the game data. If preparation keeps failing, "
            "use the matching Prepare HTML on a computer, then copy the generated data folder beside EBOOT.PBP.");
        screen_error(portable_assets_error(status));
    }
    else {
        screen_log("Assets ready",NULL,result.files,result.files,1);
        screen_stage(3);
        screen_row(ROW_PHASE,"Assets ready",INK_GREEN);
        screen_row(ROW_LABEL,"",INK_SOFT);screen_row(ROW_COUNT,"",INK_CREAM);
        screen_bar(1,1,INK_GREEN);
        screen_share("100%");
    }
    /* Setup pixels already reside in VRAM. Release the temporary 255KiB
       image on both success and failure, before any game loaders run. */
    screen_background_free();
    /* A game boot that needed verification has overwritten the original
       warning with the 8888 setup UI. Restore the game-format front buffer.
       The converter alone never requested the warning and keeps its UI. */
    if(!status && restore_startup){portable_assets_show_startup();screen_startup_pending=0;}
    return status;
#else
    return portable_assets_init(&result,NULL);
#endif
}
#else
int portable_assets_bootstrap(void){return 0;}
void portable_assets_setup_request_exit(void){}
int portable_assets_setup_exiting(void){return 0;}
#endif
#if !defined(__PSP__) || !JGR_PORTABLE_ASSETS
void portable_assets_setup_tick(void){}
void portable_assets_show_startup(void){}
#endif
