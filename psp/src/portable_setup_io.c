/* Memory Stick access for first-launch setup.
 *
 * The PSP's file manager gives each device a quota of descriptors and answers
 * 0x80020320 once it is used up. Calls that take a path (getstat, remove,
 * rename, mkdir) borrow a descriptor while they run, so they are refused as
 * well. The C library turns only 0x8001xxxx results into errno: this refusal
 * reached its callers as a failure with whatever errno held before, and
 * setup stopped with "errno 0". The quota is not documented, other modules
 * share it, and PPSSPP does not apply it.
 *
 * The converter is linked with --wrap for the calls below, which also covers
 * the C library's own use of them. Files it opens on the card get handles of
 * this module's own, so that an idle file can be closed while its handle
 * stays valid:
 *  - when the firmware refuses a call, the file used longest ago is parked
 *    (its position noted, its descriptor closed) and the call is repeated;
 *    a parked file is reopened at its position when it is next used;
 *  - a refusal that parking cannot cure is reported as EMFILE, and any other
 *    result the C library would not translate as EIO, while the firmware's
 *    own result is kept for the log.
 *
 * The same handles spare the card work the C library would otherwise ask of
 * it. Its streams read 1 KiB at a time and seek before most reads. It also
 * has no fstat of its own: it asks for the status of an open file by name,
 * once for every stream and again to seek from the end, and each question
 * makes the card search a folder of some two thousand entries.
 *  - A file opened only for reading keeps its position here and is read in
 *    whole blocks, a few of which are kept. Large reads go straight through.
 *  - fstat on a file this module holds open is answered from its descriptor.
 *    The disc image is left out, because its times identify it. A status
 *    asked for by name always comes from the card.
 *
 * The time the firmware took for each kind of call is kept for the log.
 */
#include "portable_setup_io.h"
#if defined(__PSP__) && JGR_DEVICE_SETUP
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <errno.h>

#define TOO_MANY ((int)0x80020320)
#define AS_ERRNO(value) ((int)(0x80010000u|(unsigned)(value)))
#define FILES 32u
#define PATH_BYTES 256u
/* Handles of this module, told apart from the firmware's small descriptors. */
#define HANDLE 0x3f5d0000
#define PROBE 20u
/* With nothing left to park, another module or thread holds the quota. A
 * path call lasts milliseconds: wait a fifth of a second in all. */
#define TRIES 100u
#define WAIT_US 2000u
/* Reads smaller than DIRECT_BYTES are served from blocks. */
#ifndef JGR_SETUP_IO_BLOCK_SHIFT
#define JGR_SETUP_IO_BLOCK_SHIFT 14
#endif
#define BLOCK_BYTES (1u<<JGR_SETUP_IO_BLOCK_SHIFT)
#ifndef JGR_SETUP_IO_DIRECT_BYTES
#define JGR_SETUP_IO_DIRECT_BYTES BLOCK_BYTES
#endif
#define DIRECT_BYTES ((unsigned)(JGR_SETUP_IO_DIRECT_BYTES))
#define BLOCKS 8u

struct stat;
extern SceUID __real_sceIoOpen(const char *,int,SceMode);
extern int __real_sceIoClose(SceUID);
extern int __real_sceIoRead(SceUID,void *,SceSize);
extern int __real_sceIoWrite(SceUID,const void *,SceSize);
extern SceOff __real_sceIoLseek(SceUID,SceOff,int);
extern int __real_sceIoRemove(const char *);
extern int __real_sceIoMkdir(const char *,SceMode);
extern int __real_sceIoRename(const char *,const char *);
extern SceUID __real_sceIoDopen(const char *);
extern int __real_sceIoDread(SceUID,SceIoDirent *);
extern int __real_sceIoDclose(SceUID);
extern int __real_sceIoGetstat(const char *,SceIoStat *);
extern int __real__fstat(int,struct stat *);

typedef struct {
    int used;        /* 1 file, 2 directory */
    int real;        /* the firmware's descriptor, or -1 while parked */
    int busy;        /* inside a call, or being parked */
    int flags;       /* for reopening: never creates or truncates */
    int fixed;       /* cannot be reopened by this path */
    int writes;      /* opened for writing */
    int cached;      /* read-only: position kept here, small reads from blocks */
    unsigned class;  /* for the time accounts */
    unsigned stamp;  /* last use */
    unsigned serial; /* cached: names this open among the blocks */
#ifdef JGR_SETUP_IO_TRACE
    unsigned name;   /* test builds: its line in the table of names */
#endif
    SceOff at;       /* cached: this handle's position */
    SceOff real_at;  /* cached: where the firmware's descriptor stands, or -1 */
    SceOff size;     /* cached: -1 until asked */
    SceOff position; /* otherwise: where to resume once parked */
    char path[PATH_BYTES];
} File;
static File files[FILES];
static struct {unsigned serial,stamp,count;uint32_t block;} slots[BLOCKS];
/* Each block is read whole from a block boundary of its file; aligned, the
   Memory Stick fills it directly. */
static unsigned char blocks[BLOCKS][BLOCK_BYTES] __attribute__((aligned(64)));
static JgrSetupIoState state;
static JgrSetupIoTotals totals;
static char failure_names[FILES][JGR_SETUP_IO_NAME];
static unsigned failure_count,stamp,serial;
static int borrowed,probed,blocks_busy;
static SceUID setup_thread,fstat_thread[2];

static const char *leaf(const char *path)
{
    const char *name=path?path:"",*slash=strrchr(name,'/');
    return slash?slash+1:name;
}
#ifdef JGR_SETUP_IO_TRACE
/* Test builds list what was parked and refused, how large the reads of
 * read-only files were, and what other block sizes would have cost. */
static char trace[24u*1024u];
static unsigned trace_used;
static void trace_text(const char *text)
{while(*text && trace_used+2u<sizeof trace)trace[trace_used++]=*text++;}
static void trace_line(const char *what,const char *path,int value)
{
    char digits[12];unsigned n=0,v=value<0?(unsigned)-value:(unsigned)value;
    unsigned key=sceKernelCpuSuspendIntr();
    trace_text(what);trace_text(" ");trace_text(*leaf(path)?leaf(path):"-");trace_text(" ");
    if(value<0)trace_text("-");
    do digits[n++]=(char)('0'+v%10u);while(v/=10u);
    while(n && trace_used+2u<sizeof trace)trace[trace_used++]=digits[--n];
    trace_text("\n");
    sceKernelCpuResumeIntr(key);
}
const char *jgr_setup_io_trace(void){trace[trace_used]=0;return trace;}
static unsigned request_sizes[JGR_SETUP_IO_CLASSES][JGR_SETUP_IO_SIZES];
static struct {unsigned serial,stamp;uint32_t block;} trial_slot[JGR_SETUP_IO_TRIALS][BLOCKS];
static struct {unsigned calls;uint64_t bytes;} trial[JGR_SETUP_IO_CLASSES][JGR_SETUP_IO_TRIALS];
static unsigned trial_stamp;
static void request_note(unsigned class,unsigned key,uint64_t at,unsigned count)
{
    unsigned bucket=0;
    for(unsigned limit=1024u;bucket<JGR_SETUP_IO_SIZES-1u && count>=limit;limit<<=1)bucket++;
    request_sizes[class][bucket]++;
    if(!count)return;
    for(unsigned t=0;t<JGR_SETUP_IO_TRIALS;t++){
        unsigned shift=12u+t,bytes=1u<<shift;
        if(count>=bytes){trial[class][t].calls++;trial[class][t].bytes+=count;continue;}
        for(uint32_t block=(uint32_t)(at>>shift),last=(uint32_t)((at+count-1u)>>shift);block<=last;block++){
            unsigned held=BLOCKS,victim=0;
            for(unsigned i=0;i<BLOCKS;i++)if(trial_slot[t][i].serial==key && trial_slot[t][i].block==block){held=i;break;}
            if(held==BLOCKS){
                for(unsigned i=0;i<BLOCKS;i++){
                    if(!trial_slot[t][i].serial){victim=i;break;}
                    if((int)(trial_slot[t][i].stamp-trial_slot[t][victim].stamp)<0)victim=i;
                }
                held=victim;trial_slot[t][held].serial=key;trial_slot[t][held].block=block;
                trial[class][t].calls++;trial[class][t].bytes+=bytes;
            }
            trial_slot[t][held].stamp=++trial_stamp;
        }
    }
}
/* Reads and writes of each temporary file, by name. */
#define NAMES 48u
static void name_copy(char *out,const char *path);
static struct {char name[JGR_SETUP_IO_NAME];uint32_t opens,reads,small_reads,writes,small_writes;uint64_t read_bytes,write_bytes;} names[NAMES];
static unsigned name_of(const char *path,unsigned class)
{
    if(class!=JGR_SETUP_IO_CACHE && class!=JGR_SETUP_IO_SPILL)return NAMES-1u;
    char name[JGR_SETUP_IO_NAME];name_copy(name,path);
    for(unsigned i=0;i<NAMES-1u;i++){
        if(!names[i].name[0])memcpy(names[i].name,name,sizeof name);
        if(!strcmp(names[i].name,name))return i;
    }
    return NAMES-1u;
}
static void name_moved(unsigned index,int write,int bytes)
{
    if(bytes<0)bytes=0;
    if(write){names[index].writes++;names[index].write_bytes+=(unsigned)bytes;if(bytes<4096)names[index].small_writes++;}
    else{names[index].reads++;names[index].read_bytes+=(unsigned)bytes;if(bytes<4096)names[index].small_reads++;}
}
int jgr_setup_io_name(unsigned index,const char **name,unsigned counts[5],unsigned kib[2])
{
    if(index>=NAMES || !names[index].name[0])return 0;
    *name=names[index].name;counts[0]=names[index].opens;counts[1]=names[index].reads;counts[2]=names[index].small_reads;
    counts[3]=names[index].writes;counts[4]=names[index].small_writes;
    kib[0]=(unsigned)(names[index].read_bytes>>10);kib[1]=(unsigned)(names[index].write_bytes>>10);return 1;
}
/* Calls by the job that was running, as the installer names it. */
#define JOBS 100u
static struct {uint32_t calls,microseconds;} job_work[JOBS][JGR_SETUP_IO_CLASSES][JGR_SETUP_IO_KINDS];
static unsigned job;
void jgr_setup_io_job(unsigned number){job=number<JOBS?number:JOBS-1u;}
void jgr_setup_io_job_work(unsigned number,unsigned class,unsigned kind,unsigned *calls,unsigned *milliseconds)
{*calls=job_work[number][class][kind].calls;*milliseconds=(job_work[number][class][kind].microseconds+500u)/1000u;}
unsigned jgr_setup_io_request_sizes(unsigned class,unsigned bucket){return request_sizes[class][bucket];}
void jgr_setup_io_trial(unsigned class,unsigned index,unsigned *calls,unsigned *kib)
{*calls=trial[class][index].calls;*kib=(unsigned)(trial[class][index].bytes>>10);}
#else
#define trace_line(what,path,value) ((void)0)
#define request_note(class,key,at,count) ((void)0)
#define name_moved(index,write,bytes) ((void)0)
#endif

static int on_card(const char *path)
{
    if(!path)return 0;
    if(!strchr(path,':'))return 1; /* relative to the application folder */
    return !strncmp(path,"ms0:",4) || !strncmp(path,"ef0:",4) ||
           !strncmp(path,"fatms0:",7) || !strncmp(path,"fatef0:",7);
}
static void name_copy(char *out,const char *path)
{
    const char *name=leaf(path);size_t n=strlen(name);
    if(n>=JGR_SETUP_IO_NAME){name+=n-(JGR_SETUP_IO_NAME-1u);n=JGR_SETUP_IO_NAME-1u;}
    memcpy(out,name,n);out[n]=0;
}
/* Whether two names mean one file: FAT ignores case, and a device has more
 * than one name. */
static int same(const char *a,const char *b)
{
    const char *device=strchr(a,':'),*other=strchr(b,':');
    if(device)a=device+1;
    if(other)b=other+1;
    for(;;a++,b++){
        unsigned char x=(unsigned char)*a,y=(unsigned char)*b;
        if(x>='A' && x<='Z')x=(unsigned char)(x+('a'-'A'));
        if(y>='A' && y<='Z')y=(unsigned char)(y+('a'-'A'));
        if(x!=y)return 0;
        if(!x)return 1;
    }
}
static int ends(const char *name,const char *suffix)
{
    size_t n=strlen(name),m=strlen(suffix);
    return n>=m && !strcmp(name+n-m,suffix);
}
static unsigned classify(const char *path)
{
    if(!path)return JGR_SETUP_IO_OTHER;
    const char *name=leaf(path),*data=strstr(path,"/data/");
    if(!strcmp(name,"install.recipe"))return JGR_SETUP_IO_RECIPE;
    if(!data)return on_card(path)?JGR_SETUP_IO_SOURCE:JGR_SETUP_IO_OTHER;
    if(!strncmp(data,"/data/assets/adx/",17))return ends(name,".setup-tmp")?JGR_SETUP_IO_AUDIO_STAGED:JGR_SETUP_IO_AUDIO;
    if(!strncmp(data,"/data/assets/",13))return ends(name,".setup-tmp")?JGR_SETUP_IO_STAGED:JGR_SETUP_IO_ASSET;
    if(!strcmp(name,"setup-scratch.tmp"))return JGR_SETUP_IO_SPILL;
    if(!strncmp(data,"/data/cache/",12))return JGR_SETUP_IO_CACHE;
    return JGR_SETUP_IO_OTHER;
}
/* A file being created is counted apart from one read back. Outputs are
 * written under their own names, so the name alone no longer says which. */
static unsigned classify_open(const char *path,int kind,int flags)
{
    unsigned class=classify(path);
    if(kind==1 && (flags&PSP_O_CREAT)){
        if(class==JGR_SETUP_IO_ASSET)class=JGR_SETUP_IO_STAGED;
        else if(class==JGR_SETUP_IO_AUDIO)class=JGR_SETUP_IO_AUDIO_STAGED;
    }
    return class;
}
static File *file_of(SceUID handle)
{
    unsigned slot=(unsigned)handle-(unsigned)HANDLE;
    return slot<FILES && files[slot].used?files+slot:NULL;
}
/* A descriptor is reserved for the duration of a call and, for an open that
 * succeeds, until its close. Test builds apply the quota PPSSPP lacks. */
static int reserve(void)
{
    int granted=1;unsigned key=sceKernelCpuSuspendIntr();
#ifdef JGR_SETUP_FD_LIMIT
    if(state.open+borrowed>=JGR_SETUP_FD_LIMIT)granted=0;
#endif
    if(granted && state.open+ ++borrowed>state.peak)state.peak=state.open+borrowed;
    sceKernelCpuResumeIntr(key);return granted;
}
/* The call is over: the descriptor is returned, or kept by an open file. */
static void settle(int kept)
{
    unsigned key=sceKernelCpuSuspendIntr();borrowed--;state.open+=kept;sceKernelCpuResumeIntr(key);
}
/* One firmware call. Statistics only: the two setup threads may rarely lose
 * a count. */
static void spent(unsigned class,unsigned kind,uint32_t started,uint32_t bytes)
{
    uint32_t elapsed=(uint32_t)(sceKernelGetSystemTimeLow()-started);
    state.work[class][kind].calls++;state.work[class][kind].bytes+=bytes;
    if(bytes<4096u)state.work[class][kind].small++;
    state.work[class][kind].microseconds+=elapsed;
    totals.calls++;totals.microseconds+=elapsed;
#ifdef JGR_SETUP_IO_TRACE
    job_work[job][class][kind].calls++;job_work[job][class][kind].microseconds+=elapsed;
#endif
    if(kind==JGR_SETUP_IO_WRITE)totals.write_bytes+=bytes;
    else if(kind==JGR_SETUP_IO_READ){totals.read_bytes+=bytes;if(class==JGR_SETUP_IO_SOURCE)totals.source_bytes+=bytes;}
}
static SceOff seek_real(File *f,SceOff offset,int whence)
{
    uint32_t started=sceKernelGetSystemTimeLow();
    SceOff result=__real_sceIoLseek(f->real,offset,whence);
    spent(f->class,JGR_SETUP_IO_SEEK,started,0);return result;
}
static int close_real(File *f,int kind,unsigned work)
{
    uint32_t started=sceKernelGetSystemTimeLow();
    int result=kind==1?__real_sceIoClose(f->real):__real_sceIoDclose(f->real);
    spent(f->class,work,started,0);
    unsigned key=sceKernelCpuSuspendIntr();f->real=-1;state.open--;sceKernelCpuResumeIntr(key);
    return result;
}
/* A missing file and an existing directory are ordinary answers. */
static int finish(const char *operation,const char *path,int result,unsigned tries)
{
    unsigned code=(unsigned)result;
    if(result>=0){
        if(tries){unsigned key=sceKernelCpuSuspendIntr();state.recovered++;sceKernelCpuResumeIntr(key);}
        return result;
    }
    if(code==(0x80010000u|ENOENT) || code==(0x80010000u|EEXIST))return result;
    char name[JGR_SETUP_IO_NAME];name_copy(name,path);
    trace_line(result==TOO_MANY?"denied":operation,path,result==TOO_MANY?state.open:result);
    int worker=setup_thread && sceKernelGetThreadId()!=setup_thread;
    unsigned key=sceKernelCpuSuspendIntr();
    state.errors++;if(result==TOO_MANY)state.denied++;
    if(!state.failures++){
        state.result=result;state.worker=worker;
        strncpy(state.operation,operation,sizeof state.operation-1);
        memcpy(state.name,name,sizeof name);
        failure_count=0;
        for(unsigned i=0;i<FILES;i++)if(files[i].used && files[i].real>=0)name_copy(failure_names[failure_count++],files[i].path);
    }
    sceKernelCpuResumeIntr(key);
    if(result==TOO_MANY)return AS_ERRNO(EMFILE);
    if((code&0x80010000u)!=0x80010000u)return AS_ERRNO(EIO);
    return result;
}
/* One thread uses a file at a time, but the other may be parking it. */
static void take(File *f)
{
    for(;;){
        unsigned key=sceKernelCpuSuspendIntr();
        if(!f->busy){f->busy=1;f->stamp=++stamp;sceKernelCpuResumeIntr(key);return;}
        sceKernelCpuResumeIntr(key);sceKernelDelayThread(500);
    }
}
static void give(File *f){f->busy=0;}
/* Close the idle file used longest ago and remember where it was. */
static int park(void)
{
    for(;;){
        File *f=NULL;
        unsigned key=sceKernelCpuSuspendIntr();
        for(unsigned i=0;i<FILES;i++){
            File *c=files+i;
            if(c->used==1 && !c->fixed && !c->busy && c->real>=0 && (!f || (int)(c->stamp-f->stamp)<0))f=c;
        }
        if(f)f->busy=1;
        sceKernelCpuResumeIntr(key);
        if(!f)return 0;
        SceOff position=f->cached?f->at:seek_real(f,0,PSP_SEEK_CUR);
        if(position<0){f->fixed=1;give(f);continue;}
        f->position=position;
        int closed=close_real(f,1,JGR_SETUP_IO_CLOSE);
        key=sceKernelCpuSuspendIntr();state.parked++;sceKernelCpuResumeIntr(key);
        trace_line("park",f->path,(int)position);
        if(closed<0)finish("close",f->path,closed,0);
        give(f);return 1;
    }
}
/* A refused call is repeated once something was parked, or after a pause. */
static int again(unsigned *tries,int result)
{
    if(result!=TOO_MANY)return 0;
    if(!*tries){unsigned key=sceKernelCpuSuspendIntr();state.refused++;sceKernelCpuResumeIntr(key);}
    if(*tries>=TRIES)return 0;
    ++*tries;
    if(!park())sceKernelDelayThread(WAIT_US);
    return 1;
}
/* Reopen a parked file where it was. The caller has taken it. */
static int resume(File *f)
{
    if(f->real>=0)return 0;
    int result;unsigned tries=0;
    do{
        if(!reserve())result=TOO_MANY;
        else{
            uint32_t started=sceKernelGetSystemTimeLow();
            result=__real_sceIoOpen(f->path,f->flags,0777);
            spent(f->class,JGR_SETUP_IO_OPEN,started,0);
            settle(result>=0);
        }
    }while(again(&tries,result));
    if(result<0)return finish("reopen",f->path,result,0);
    f->real=result;f->real_at=0;
    if(!f->cached && f->position && seek_real(f,f->position,PSP_SEEK_SET)!=f->position){
        close_real(f,1,JGR_SETUP_IO_CLOSE);
        return finish("reopen",f->path,AS_ERRNO(EIO),0);
    }
    trace_line("resume",f->path,(int)(f->cached?f->at:f->position));
    return 0;
}

/* Files opened only for reading. Both setup threads may read. */
static void blocks_take(void)
{
    for(;;){
        unsigned key=sceKernelCpuSuspendIntr();
        if(!blocks_busy){blocks_busy=1;sceKernelCpuResumeIntr(key);return;}
        sceKernelCpuResumeIntr(key);sceKernelDelayThread(200);
    }
}
static void blocks_give(void){blocks_busy=0;}
static int read_real(File *f,SceOff at,void *data,unsigned count)
{
    int result=resume(f);
    if(result<0)return result;
    if(f->real_at!=at){
        SceOff moved=seek_real(f,at,PSP_SEEK_SET);
        if(moved!=at){f->real_at=-1;return finish("seek",f->path,moved<0?(int)moved:AS_ERRNO(EIO),0);}
    }
    uint32_t started=sceKernelGetSystemTimeLow();
    result=__real_sceIoRead(f->real,data,count);
    spent(f->class,JGR_SETUP_IO_READ,started,result>0?(uint32_t)result:0);
    name_moved(f->name,0,result);
    if(result<0){f->real_at=-1;return finish("read",f->path,result,0);}
    f->real_at=at+result;return result;
}
static int read_cached(File *f,unsigned char *data,unsigned count)
{
    request_note(f->class,f->serial,(uint64_t)f->at,count);
    if(count>=DIRECT_BYTES){
        /* The caller buffers for itself. */
        int result=read_real(f,f->at,data,count);
        if(result>0)f->at+=result;
        return result;
    }
    int total=0,asked=0,result=0;
    blocks_take();
    while(count){
        uint64_t at=(uint64_t)f->at;
        uint32_t block=(uint32_t)(at>>JGR_SETUP_IO_BLOCK_SHIFT);
        unsigned offset=(unsigned)(at&(BLOCK_BYTES-1u)),held=BLOCKS;int loaded=0;
        for(unsigned i=0;i<BLOCKS;i++)if(slots[i].serial==f->serial && slots[i].block==block){held=i;break;}
        if(held==BLOCKS){
            held=0;
            for(unsigned i=0;i<BLOCKS;i++){
                if(!slots[i].serial){held=i;break;}
                if((int)(slots[i].stamp-slots[held].stamp)<0)held=i;
            }
            slots[held].serial=0;
            result=read_real(f,(SceOff)((uint64_t)block<<JGR_SETUP_IO_BLOCK_SHIFT),blocks[held],BLOCK_BYTES);
            asked=loaded=1;
            if(result<0)break;
            slots[held].serial=f->serial;slots[held].block=block;slots[held].count=(unsigned)result;
        }
        slots[held].stamp=++stamp;
        if(offset>=slots[held].count){
            /* Past what the block holds: the end of the file, unless the
             * card gave less than was asked. It was just asked, or is now. */
            if(loaded)break;
            result=read_real(f,(SceOff)(((uint64_t)block<<JGR_SETUP_IO_BLOCK_SHIFT)+slots[held].count),
                blocks[held]+slots[held].count,BLOCK_BYTES-slots[held].count);
            asked=1;
            if(result<=0)break;
            slots[held].count+=(unsigned)result;
            continue;
        }
        unsigned n=slots[held].count-offset;if(n>count)n=count;
        memcpy(data,blocks[held]+offset,n);data+=n;count-=n;total+=(int)n;f->at+=n;
    }
    blocks_give();
    if(!asked)state.spared_reads++;
    /* What was read before a failure is delivered; the failure recurs. */
    return total?total:result<0?result:0;
}
/* The size of a file opened for reading cannot change while it is cached. */
static SceOff size_cached(File *f)
{
    if(f->size<0){
        int result=resume(f);
        if(result<0)return result;
        SceOff size=seek_real(f,0,PSP_SEEK_END);
        f->real_at=size;
        if(size<0)return finish("seek",f->path,(int)size,0);
        f->size=size;
    }
    return f->size;
}
static SceOff seek_cached(File *f,SceOff offset,int whence)
{
    SceOff base=0;
    if(whence==PSP_SEEK_CUR)base=f->at;
    else if(whence==PSP_SEEK_END){if((base=size_cached(f))<0)return base;}
    else if(whence!=PSP_SEEK_SET)return AS_ERRNO(EINVAL);
    if(base+offset<0)return AS_ERRNO(EINVAL);
    state.spared_seeks++;
    return f->at=base+offset;
}
/* From here on the firmware keeps this file's position. The caller has
 * taken it. */
static void uncache(File *f)
{
    if(f->real>=0 && seek_real(f,f->at,PSP_SEEK_SET)!=f->at)close_real(f,1,JGR_SETUP_IO_CLOSE);
    f->position=f->at;f->cached=0;f->serial=0;
}
/* Another call is about to change this file: what a reader holds of it in
 * blocks would go stale. A relative name could be any of them. */
static void demote(const char *path,int by_leaf)
{
    int every=!by_leaf && !strchr(path,':');
    for(unsigned i=0;i<FILES;i++){
        File *f=files+i;
        if(f->used!=1 || !f->cached)continue;
        if(!every && !(by_leaf?same(leaf(f->path),leaf(path)):same(f->path,path)))continue;
        take(f);
        if(f->used==1 && f->cached)uncache(f);
        give(f);
    }
}
/* fstat: the C library has only the name the file was opened by. Answer for
 * a file this module holds open from its descriptor, which knows the length
 * before the card's folder does. The C library wants to hear that it is a
 * regular file, and how long; the times are not the card's. */
static int in_fstat(void)
{
    SceUID thread=sceKernelGetThreadId();
    return fstat_thread[0]==thread || fstat_thread[1]==thread;
}
static int stat_open(const char *path,SceIoStat *out)
{
    File *f=NULL;
    for(unsigned i=0;i<FILES;i++){
        File *c=files+i;
        if(c->used==1 && c->class!=JGR_SETUP_IO_SOURCE && (!f || c->writes) && same(c->path,path))f=c;
    }
    if(!f)return 0;
    take(f);
    if(f->used!=1 || f->class==JGR_SETUP_IO_SOURCE || !same(f->path,path)){give(f);return 0;}
    SceOff size;
    if(f->cached)size=size_cached(f);
    else if((size=resume(f))>=0){
        SceOff position=seek_real(f,0,PSP_SEEK_CUR);
        size=position<0?position:seek_real(f,0,PSP_SEEK_END);
        if(size>=0 && seek_real(f,position,PSP_SEEK_SET)!=position)size=AS_ERRNO(EIO);
        if(size<0)size=finish("seek",f->path,(int)size,0);
    }
    give(f);
    if(size<0)return (int)size;
    memset(out,0,sizeof *out);
    out->st_mode=FIO_S_IFREG|FIO_S_IRWXU|FIO_S_IRWXG|FIO_S_IRWXO;
    out->st_attr=FIO_SO_IFREG|FIO_SO_IROTH|FIO_SO_IWOTH|FIO_SO_IXOTH;
    out->st_size=size;
    out->sce_st_ctime.year=out->sce_st_atime.year=out->sce_st_mtime.year=2000;
    out->sce_st_ctime.month=out->sce_st_atime.month=out->sce_st_mtime.month=1;
    out->sce_st_ctime.day=out->sce_st_atime.day=out->sce_st_mtime.day=1;
    return 1;
}
int __wrap__fstat(int fd,struct stat *out)
{
    SceUID thread=sceKernelGetThreadId();int slot=-1;
    unsigned key=sceKernelCpuSuspendIntr();
    for(int i=0;i<2 && slot<0;i++)if(!fstat_thread[i]){fstat_thread[i]=thread;slot=i;}
    sceKernelCpuResumeIntr(key);
    int result=__real__fstat(fd,out);
    if(slot>=0)fstat_thread[slot]=0;
    return result;
}

static File *file_new(const char *path,int kind,int flags)
{
    File *f=NULL;int open=0,written=0;
    int writes=kind==1 && (flags&(PSP_O_WRONLY|PSP_O_APPEND|PSP_O_CREAT|PSP_O_TRUNC))!=0;
    size_t n=strlen(path);
    /* A relative path follows the working directory, so only a complete
     * one names the same file again later. */
    int fixed=kind!=1 || n>=PATH_BYTES || !strchr(path,':');
    unsigned key=sceKernelCpuSuspendIntr();
    for(unsigned i=0;i<FILES;i++){
        if(!files[i].used){if(!f && !files[i].busy)f=files+i;continue;}
        open++;
        if(files[i].used==1 && files[i].writes && (files[i].fixed || same(files[i].path,path)))written=1;
    }
    if(f){
        f->used=kind;f->busy=1;f->real=-1;f->stamp=++stamp;f->position=0;
        f->writes=writes;f->fixed=fixed;
        f->cached=kind==1 && !writes && !written && !fixed;
        if(f->cached && !(f->serial=++serial))f->serial=++serial;
        f->at=0;f->real_at=0;f->size=-1;
        if(open+1>state.wanted)state.wanted=open+1;
    }
    sceKernelCpuResumeIntr(key);
    if(!f)return NULL;
    if(n>=PATH_BYTES){path+=n-(PATH_BYTES-1u);n=PATH_BYTES-1u;}
    memcpy(f->path,path,n);f->path[n]=0;
    f->flags=flags&~(PSP_O_CREAT|PSP_O_TRUNC|PSP_O_EXCL);
    f->class=classify_open(path,kind,flags);
#ifdef JGR_SETUP_IO_TRACE
    f->name=name_of(path,f->class);names[f->name].opens++;
#endif
    return f;
}
static void file_free(File *f)
{
    unsigned key=sceKernelCpuSuspendIntr();f->used=0;f->cached=0;f->serial=0;f->busy=0;sceKernelCpuResumeIntr(key);
}
/* Both kinds of open: keep the firmware's descriptor behind a handle. */
static SceUID opened(const char *operation,unsigned work,const char *path,int kind,int flags,SceMode mode)
{
    uint32_t started=sceKernelGetSystemTimeLow();
    int result;unsigned tries=0,class=classify_open(path,kind,flags);
    if(!on_card(path)){
        result=kind==1?__real_sceIoOpen(path,flags,mode):__real_sceIoDopen(path);
        spent(class,work,started,0);return finish(operation,path,result,0);
    }
    if(kind==1 && (flags&(PSP_O_WRONLY|PSP_O_APPEND|PSP_O_CREAT|PSP_O_TRUNC)))demote(path,0);
    File *f=file_new(path,kind,flags);
    if(!f){spent(class,work,started,0);return finish(operation,path,AS_ERRNO(EMFILE),0);}
    do{
        if(!reserve())result=TOO_MANY;
        else{
            started=sceKernelGetSystemTimeLow();
            result=kind==1?__real_sceIoOpen(path,flags,mode):__real_sceIoDopen(path);
            spent(class,work,started,0);
            settle(result>=0);
        }
    }while(again(&tries,result));
    if(result>=0){f->real=result;give(f);result=HANDLE+(int)(f-files);}
    else file_free(f);
    return finish(operation,path,result,tries);
}
static int closed(const char *operation,unsigned work,SceUID fd,int kind)
{
    File *f=file_of(fd);int result=0;char name[JGR_SETUP_IO_NAME]="";
    if(!f){
        uint32_t started=sceKernelGetSystemTimeLow();
        result=kind==1?__real_sceIoClose(fd):__real_sceIoDclose(fd);
        spent(JGR_SETUP_IO_OTHER,work,started,0);
    }else{
        take(f);name_copy(name,f->path);
        if(f->real>=0)result=close_real(f,kind,work);
        file_free(f);
    }
    return finish(operation,name,result,0);
}
SceUID __wrap_sceIoOpen(const char *path,int flags,SceMode mode)
{return opened("open",JGR_SETUP_IO_OPEN,path,1,flags,mode);}
int __wrap_sceIoClose(SceUID fd)
{return closed("close",JGR_SETUP_IO_CLOSE,fd,1);}
SceUID __wrap_sceIoDopen(const char *path)
{return opened("dopen",JGR_SETUP_IO_DIRECTORY,path,2,0,0);}
int __wrap_sceIoDclose(SceUID fd)
{return closed("dclose",JGR_SETUP_IO_DIRECTORY,fd,2);}
int __wrap_sceIoDread(SceUID fd,SceIoDirent *entry)
{
    uint32_t started=sceKernelGetSystemTimeLow();
    File *f=file_of(fd);
    int result=__real_sceIoDread(f?f->real:fd,entry);
    spent(f?f->class:JGR_SETUP_IO_OTHER,JGR_SETUP_IO_DIRECTORY,started,0);
    return result<0?finish("dread",f?f->path:NULL,result,0):result;
}
/* Path calls: the descriptor is only borrowed. */
static int path_call(unsigned kind,const char *operation,const char *path,const char *other,SceIoStat *out)
{
    int counted=on_card(path),result;unsigned tries=0,class=classify(path);
    do{
        if(counted && !reserve()){result=TOO_MANY;continue;}
        uint32_t started=sceKernelGetSystemTimeLow();
        result=kind==JGR_SETUP_IO_STAT?__real_sceIoGetstat(path,out):
               kind==JGR_SETUP_IO_REMOVE?__real_sceIoRemove(path):
               kind==JGR_SETUP_IO_RENAME?__real_sceIoRename(path,other):__real_sceIoMkdir(path,0777);
        spent(class,kind,started,0);
        if(counted)settle(0);
    }while(again(&tries,result));
    return finish(operation,path,result,tries);
}
int __wrap_sceIoGetstat(const char *path,SceIoStat *out)
{
    if(path && on_card(path) && in_fstat()){
        int answered=stat_open(path,out);
        if(answered<0)return answered;
        if(answered){state.spared_stats++;return 0;}
    }
    return path_call(JGR_SETUP_IO_STAT,"stat",path,NULL,out);
}
int __wrap_sceIoRemove(const char *path)
{
    if(path && on_card(path))demote(path,0);
    return path_call(JGR_SETUP_IO_REMOVE,"remove",path,NULL,NULL);
}
int __wrap_sceIoRename(const char *from,const char *to)
{
    /* The new name may be given without its folder. */
    if(from && to && on_card(from)){demote(from,0);demote(to,1);}
    return path_call(JGR_SETUP_IO_RENAME,"rename",from,to,NULL);
}
int __wrap_sceIoMkdir(const char *path,SceMode mode)
{(void)mode;return path_call(JGR_SETUP_IO_DIRECTORY,"mkdir",path,NULL,NULL);}
int __wrap_sceIoRead(SceUID fd,void *data,SceSize size)
{
    File *f=file_of(fd);int result;
    if(!f){
        uint32_t started=sceKernelGetSystemTimeLow();
        result=__real_sceIoRead(fd,data,size);
        spent(JGR_SETUP_IO_OTHER,JGR_SETUP_IO_READ,started,result>0?(uint32_t)result:0);
        return result<0?finish("read",NULL,result,0):result;
    }
    take(f);
    if(f->cached)result=read_cached(f,data,size);
    else if((result=resume(f))>=0){
        uint32_t started=sceKernelGetSystemTimeLow();
        result=__real_sceIoRead(f->real,data,size);
        spent(f->class,JGR_SETUP_IO_READ,started,result>0?(uint32_t)result:0);
        name_moved(f->name,0,result);
        if(result<0)result=finish("read",f->path,result,0);
    }
    give(f);
    return result;
}
int __wrap_sceIoWrite(SceUID fd,const void *data,SceSize size)
{
    File *f=file_of(fd);int result=0;
    if(f){
        take(f);
        /* Not opened for writing: the firmware will say so, at its place. */
        if(f->cached)uncache(f);
        result=resume(f);
    }
    if(result>=0){
        uint32_t started=sceKernelGetSystemTimeLow();
        result=__real_sceIoWrite(f?f->real:fd,data,size);
        spent(f?f->class:JGR_SETUP_IO_OTHER,JGR_SETUP_IO_WRITE,started,result>0?(uint32_t)result:0);
        if(f)name_moved(f->name,1,result);
        if(result<0)result=finish("write",f?f->path:NULL,result,0);
    }
    if(f)give(f);
    return result;
}
SceOff __wrap_sceIoLseek(SceUID fd,SceOff offset,int whence)
{
    File *f=file_of(fd);SceOff result;
    if(!f){
        uint32_t started=sceKernelGetSystemTimeLow();
        result=__real_sceIoLseek(fd,offset,whence);
        spent(JGR_SETUP_IO_OTHER,JGR_SETUP_IO_SEEK,started,0);
        return result;
    }
    take(f);
    if(f->cached)result=seek_cached(f,offset,whence);
    else if((result=resume(f))>=0)result=seek_real(f,offset,whence);
    give(f);
    return result;
}

void jgr_setup_io_begin(const char *existing_file)
{
    setup_thread=sceKernelGetThreadId();
    if(probed || !on_card(existing_file))return;
    probed=1;
    /* Measure the quota while setup holds almost nothing: open one file
     * read-only until the firmware refuses, then close every copy. */
    SceUID fd[PROBE];unsigned count=0;int refusal=0,peak=state.peak;
    while(count<PROBE){
        if(!reserve()){refusal=1;break;}
        SceUID copy=__real_sceIoOpen(existing_file,PSP_O_RDONLY,0);
        if(copy<0){settle(0);refusal=copy==TOO_MANY;break;}
        fd[count++]=copy;
    }
    int limit=refusal?state.open+(int)count:0;
    while(count){__real_sceIoClose(fd[--count]);settle(0);}
    state.peak=peak;state.limit=limit;
}
void jgr_setup_io_mark(void)
{
    unsigned key=sceKernelCpuSuspendIntr();
    state.failures=0;state.result=0;state.worker=0;state.operation[0]=0;state.name[0]=0;failure_count=0;
    sceKernelCpuResumeIntr(key);
}
void jgr_setup_io_totals(JgrSetupIoTotals *out)
{
    unsigned key=sceKernelCpuSuspendIntr();*out=totals;sceKernelCpuResumeIntr(key);
}
void jgr_setup_io_state(JgrSetupIoState *out)
{
    unsigned key=sceKernelCpuSuspendIntr();*out=state;sceKernelCpuResumeIntr(key);
}
size_t jgr_setup_io_files(char *out,size_t size,int at_failure)
{
    static char names[FILES][JGR_SETUP_IO_NAME];unsigned count=0;size_t used=0;
    unsigned key=sceKernelCpuSuspendIntr();
    if(at_failure){count=failure_count;memcpy(names,failure_names,sizeof names);}
    else for(unsigned i=0;i<FILES;i++)if(files[i].used && files[i].real>=0)name_copy(names[count++],files[i].path);
    sceKernelCpuResumeIntr(key);
    if(!size)return 0;
    for(unsigned i=0;i<count;i++){
        size_t n=strlen(names[i]);if(used+n+2>size)break;
        if(used)out[used++]='|';
        memcpy(out+used,names[i],n);used+=n;
    }
    out[used]=0;return used;
}
#endif
