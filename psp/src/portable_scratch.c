/* Setup-only, bounded RAM streams that overflow into one shared spill file.
 * No payload is retained after conversion or linked into game execution. */
#define JGR_PORTABLE_ASSETS_IMPLEMENTATION 1
#include "portable_assets.h"
#undef fopen
#undef stat
#undef remove
#undef rename
#include "portable_scratch.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include <sys/stat.h>
#ifdef __PSP__
#include <malloc.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
/* X/Open-only host test builds hide this BSD declaration, although the
 * function remains available. Match Darwin's public callback ABI. */
extern FILE *funopen(const void *,int (*)(void *,char *,int),
    int (*)(void *,const char *,int),fpos_t (*)(void *,fpos_t,int),int (*)(void *));
#endif
#if defined(__linux__) || defined(__EMSCRIPTEN__)
#include <sys/types.h>
/* Keep the cookie ABI available when a force-included portability header has
 * already included stdio before this file can set feature-test macros. */
typedef struct {
    ssize_t (*read)(void *,char *,size_t);
    ssize_t (*write)(void *,const char *,size_t);
    int (*seek)(void *,int64_t *,int);
    int (*close)(void *);
} JgrCookieFunctions;
extern FILE *jgr_cookie_open(void *,const char *,JgrCookieFunctions) __asm__("fopencookie");
#endif

typedef struct Scratch {
    JgrScratchPool *pool;
    struct Scratch *next;
    FILE *stream;
    /* A resident stream keeps everything in data. A spilled stream keeps
     * bytes [0,stored) in blocks of the pool's file and only its newest,
     * not yet written bytes [stored,size) in data, its tail of up to
     * capacity bytes. The pool can take a tail back (capacity 0); the
     * stream then asks for another of tail bytes when it is next appended. */
    unsigned char *data;
    size_t capacity,size,position,stored,tail;
    uint16_t *block;
    unsigned blocks,block_capacity;
    int disk,discard;
    unsigned views;
    char path[];
} Scratch;

#define SCRATCH_PAGE_BYTES 4096u
#define SCRATCH_PAGE_COUNT 16u
#define SCRATCH_WRITE_BYTES (64u*1024u)
#define SCRATCH_TAIL_BYTES (16u*1024u)
/* Blocks are whole multiples of a cache page. The count keeps every offset
 * of the spill file below 2 GiB, the range of a 32-bit long. */
#define SCRATCH_BLOCK_BYTES (64u*1024u)
#define SCRATCH_BLOCK_LIMIT 32767u
enum {SCRATCH_READING=1,SCRATCH_WRITING=2};
typedef struct {
    Scratch *owner;
    size_t at,count;
    uint32_t age;
    unsigned char data[SCRATCH_PAGE_BYTES];
} ScratchPage;
/* Pages serve indexed reads. A stream read back in order is fetched through
 * the read-ahead buffer instead, up to a block per card call. A cache made
 * while memory is short has pages only. */
typedef struct {
    ScratchPage page[SCRATCH_PAGE_COUNT];uint32_t clock;
    Scratch *last,*ahead_owner;
    size_t last_at,ahead_at,ahead_count;
    unsigned run;
    int has_ahead;
    unsigned char ahead[];
} ScratchCache;
static ScratchCache *cache_new(void)
{
    int saved=errno,ahead=1;
    ScratchCache *cache=malloc(sizeof *cache+SCRATCH_BLOCK_BYTES);
    if(!cache){ahead=0;cache=malloc(sizeof *cache);}
    if(cache){
        cache->clock=0;cache->last=cache->ahead_owner=NULL;cache->run=0;cache->has_ahead=ahead;
        for(unsigned i=0;i<SCRATCH_PAGE_COUNT;i++){cache->page[i].owner=NULL;cache->page[i].age=0;}
    }
    errno=saved;return cache;
}
static void cache_free(JgrScratchPool *p)
{free(p->read_cache);p->read_cache=NULL;p->read_cache_failed=0;}

static void invalidate(Scratch *s,size_t begin,size_t end)
{
    ScratchCache *cache=s->pool->read_cache;if(!cache)return;
    int all=begin==0 && end==SIZE_MAX;
    if(cache->ahead_owner==s && (all || (begin<cache->ahead_at+cache->ahead_count && end>cache->ahead_at)))cache->ahead_owner=NULL;
    if(all && cache->last==s)cache->last=NULL;
    for(unsigned i=0;i<SCRATCH_PAGE_COUNT;i++){
        ScratchPage *page=cache->page+i;
        if(page->owner==s && ((begin==0 && end==SIZE_MAX) ||
           (begin<page->at+page->count && end>page->at)))page->owner=NULL;
    }
}

void jgr_scratch_init(JgrScratchPool *p,size_t budget)
{memset(p,0,sizeof *p);p->budget=budget>INT_MAX?INT_MAX:budget;}
int jgr_scratch_reclaim_begin(JgrScratchPool *p,JgrScratchReclaim *scope,void (*release)(void *),void *context)
{
    if(!p || !scope || scope->pool || !release || p->reclaiming){errno=EINVAL;return -1;}
    scope->pool=p;scope->previous=p->reclaim;scope->release=release;scope->context=context;p->reclaim=scope;return 0;
}
int jgr_scratch_reclaim_end(JgrScratchReclaim *scope)
{
    if(!scope){errno=EINVAL;return -1;}
    if(!scope->pool)return 0;
    if(scope->pool->reclaim!=scope){errno=EBUSY;return -1;}
    scope->pool->reclaim=scope->previous;memset(scope,0,sizeof *scope);return 0;
}
static int reclaim_optional(JgrScratchPool *p)
{
    JgrScratchReclaim *scope=p->reclaim;if(!scope || p->reclaiming)return 0;
    void (*release)(void *)=scope->release;void *context=scope->context;
    int saved=errno;(void)jgr_scratch_reclaim_end(scope);p->reclaiming=1;
    release(context);p->reclaiming=0;errno=saved;return 1;
}
static JgrScratchPool shared_pool;
static unsigned shared_scopes;
static size_t shared_budget=JGR_SCRATCH_DEFAULT_BUDGET,shared_headroom;
#ifdef __PSP__
static size_t known_arena;
static int heap_probed;
/* Keep these calls opaque to allocation elision: the only observable result
 * of the temporary allocation is the allocator's subsequently queried arena. */
static void *(*volatile heap_allocate)(size_t)=malloc;
static void (*volatile heap_release)(void *)=free;
static void probe_heap(void)
{
    if(heap_probed)return;
    heap_probed=1;int saved=errno;
    /* _sbrk reserves PSP's program heap once, but mallinfo only reports the
     * portion already handed to malloc. Prove a reusable lower bound without
     * touching payload memory or depending on private _sbrk/kernel symbols.
     * The successful arena high-water mark remains valid after malloc trims. */
    for(size_t n=24u*1024u*1024u;n>=1024u*1024u;n-=1024u*1024u){
        struct mallinfo info=mallinfo();if(info.arena>known_arena)known_arena=info.arena;
        if(n<=info.fordblks)break;
        void *probe=heap_allocate(n);
        if(probe){info=mallinfo();if(info.arena>known_arena)known_arena=info.arena;heap_release(probe);break;}
    }
    errno=saved;
}
#endif
void jgr_scratch_heap_prove(void)
{
#ifdef __PSP__
    probe_heap();
#endif
}
size_t jgr_scratch_heap_available(void)
{
#ifdef __PSP__
    struct mallinfo info=mallinfo();if(info.arena>known_arena)known_arena=info.arena;
    return info.fordblks+(known_arena-info.arena);
#else
    return SIZE_MAX;
#endif
}
size_t jgr_scratch_heap_largest(void)
{
#ifdef __PSP__
    /* newlib's allocator lays its chunks end to end from the heap's first
     * byte, each with its size and flags in its second word; bit 0 of the
     * following chunk says whether this one is in use. The last chunk is
     * free and grows with the heap. Anything else found there ends the
     * walk without an answer. */
    struct mallinfo info=mallinfo();if(info.arena>known_arena)known_arena=info.arena;
    unsigned char *top=sbrk(0);
    if(top==(unsigned char *)-1 || !info.arena)return 0;
    for(unsigned skew=0;skew<=8;skew+=8){
        unsigned char *p=top-info.arena+skew;size_t largest=0;
        while((size_t)(top-p)>=16){
            uint32_t size,next;memcpy(&size,p+4,4);size&=~(uint32_t)7;
            if(size<16 || size>(size_t)(top-p))break;
            if((size_t)(top-p)-size<16){
                size_t n=size+(known_arena-info.arena);if(n>largest)largest=n;
                return largest>8?largest-8:0;
            }
            memcpy(&next,p+size+4,4);
            if(!(next&1u) && size>largest)largest=size;
            p+=size;
        }
    }
    return 0;
#else
    return SIZE_MAX;
#endif
}
int jgr_scratch_setup_phase(unsigned phase)
{
    if(shared_scopes || shared_pool.streams){errno=EBUSY;return -1;}
    if(phase>4){errno=EINVAL;return -1;}
    shared_budget=phase==3?JGR_SCRATCH_DEFAULT_BUDGET:18u*1024u*1024u;
    shared_headroom=phase==3?0:6u*1024u*1024u;return 0;
}
JgrScratchPool *jgr_scratch_begin(void)
{
    if(!shared_scopes){
        if(shared_pool.streams){errno=EBUSY;return NULL;}
        jgr_scratch_init(&shared_pool,shared_budget);shared_pool.headroom=shared_headroom;
#ifdef __PSP__
        if(shared_headroom)probe_heap();
#endif
    }
    shared_scopes++;return &shared_pool;
}
int jgr_scratch_end(void)
{
    if(!shared_scopes){errno=EINVAL;return -1;}
    if(--shared_scopes==0 && shared_pool.streams){errno=EBUSY;return -1;}
    return 0;
}
void jgr_scratch_mark(void){shared_pool.failure=NULL;shared_pool.failure_error=0;}
void jgr_scratch_state(JgrScratchState *out)
{
    const JgrScratchPool *p=&shared_pool;
    *out=(JgrScratchState){p->budget,p->allocated,p->peak,p->file_bytes,p->streams,p->spills,p->failure,p->failure_error};
}
/* Report the failing step rather than a bare errno: PSP's C library leaves
 * errno untouched for several firmware results, and the audio copy thread
 * shares it. The first failure of a pool is the one worth reading. */
static int spill_failed(JgrScratchPool *p,const char *step)
{
    if(!errno)errno=EIO;
    if(!p->failure){p->failure=step;p->failure_error=errno;}
    return -1;
}
static int spill_file(Scratch *s)
{
    JgrScratchPool *p=s->pool;if(p->file)return 0;
    if(!p->path){
        const char *slash=strrchr(s->path,'/');size_t directory=slash?(size_t)(slash-s->path)+1:0;
        p->path=malloc(directory+sizeof JGR_SCRATCH_SPILL_FILE);
        if(!p->path){errno=ENOMEM;return spill_failed(p,"name spill file");}
        memcpy(p->path,s->path,directory);
        memcpy(p->path+directory,JGR_SCRATCH_SPILL_FILE,sizeof JGR_SCRATCH_SPILL_FILE);
    }
    struct stat st;errno=0;
#ifdef __PSP__
    int missing=stat(p->path,&st);
#else
    int missing=lstat(p->path,&st);
#endif
    if(missing){if(errno!=ENOENT)return spill_failed(p,"check spill file");}
    else if(!S_ISREG(st.st_mode)){errno=EINVAL;return spill_failed(p,"check spill file");}
    errno=0;
    p->file=fopen(p->path,"w+b");
    if(!p->file)return spill_failed(p,"open spill file");
    /* Streams keep their own tails; this file must never hide a write from
     * the read of another stream. */
    (void)setvbuf(p->file,NULL,_IONBF,0);
    p->opens++;p->file_position=0;p->file_bytes=0;p->file_mode=0;return 0;
}
static int spill_end(JgrScratchPool *p,int report_remove)
{
    int result=0,error=0;
    if(p->file){
        FILE *file=p->file;p->file=NULL;
        if(fclose(file)){result=-1;error=errno;}
        if(remove(p->path) && errno!=ENOENT && report_remove && !result){result=-1;error=errno;}
    }
    free(p->path);p->path=NULL;free(p->free_block);p->free_block=NULL;
    p->free_capacity=p->free_blocks=p->blocks=0;p->file_bytes=0;
    if(result)errno=error;
    return result;
}
/* Reads and writes alternate on one descriptor. C requires a positioning
 * call between them, so a change of direction always seeks. */
static int file_at(JgrScratchPool *p,size_t at,int mode)
{
    if(at==p->file_position && mode==p->file_mode && !feof(p->file))return 0;
    errno=0;
    if(fseek(p->file,(long)at,SEEK_SET)){p->file_position=SIZE_MAX;return spill_failed(p,"seek spill file");}
    p->file_position=at;p->file_mode=mode;return 0;
}
static int file_put(JgrScratchPool *p,size_t at,const unsigned char *source,size_t count)
{
    int saved=errno,retried=0;
    if(file_at(p,at,SCRATCH_WRITING))return -1;
    while(count){
        size_t block=count<SCRATCH_WRITE_BYTES?count:SCRATCH_WRITE_BYTES;
        while(block){
            errno=0;
            size_t n=fwrite(source,1,block,p->file);
            source+=n;count-=n;block-=n;p->file_position+=n;
            if(!block && !ferror(p->file))break;
            /* PSP newlib can report a short transfer with no errno. On this
             * private regular file the accepted prefix has an exact offset.
             * Retry its suffix once; leave real media errors intact. */
            if(!block || errno || retried)goto failed;
            retried=1;clearerr(p->file);
            if(fseek(p->file,(long)p->file_position,SEEK_SET))goto failed;
        }
    }
    if(p->file_position>p->file_bytes)p->file_bytes=p->file_position;
    errno=saved;return 0;
failed:
    if(p->file_position>p->file_bytes)p->file_bytes=p->file_position;
    p->file_position=SIZE_MAX;
    return spill_failed(p,"write spill file");
}
static int file_write(JgrScratchPool *p,size_t at,const unsigned char *data,size_t count)
{
    static unsigned char zero[SCRATCH_TAIL_BYTES];
    /* A new block can start beyond the bytes written so far, after another
     * stream's partial block. Fill that gap rather than rely on what a seek
     * past the end of a FAT file leaves behind. */
    while(p->file_bytes<at){
        size_t n=at-p->file_bytes;if(n>sizeof zero)n=sizeof zero;
        if(file_put(p,p->file_bytes,zero,n))return -1;
    }
    return file_put(p,at,data,count);
}
static int file_read(JgrScratchPool *p,size_t at,unsigned char *data,size_t count)
{
    int saved=errno;
    if(file_at(p,at,SCRATCH_READING))return -1;
    errno=0;
    size_t n=fread(data,1,count,p->file);p->file_position+=n;
    /* Every byte below a stream's stored size was written earlier. */
    if(n!=count){p->file_position=SIZE_MAX;return spill_failed(p,"read spill file");}
    errno=saved;return 0;
}
static int block_append(Scratch *s)
{
    JgrScratchPool *p=s->pool;
    if(s->blocks==s->block_capacity){
        unsigned capacity=s->block_capacity?s->block_capacity*2u:16u;
        uint16_t *block=realloc(s->block,capacity*sizeof *block);
        if(!block){errno=ENOMEM;return spill_failed(p,"map spill block");}
        s->block=block;s->block_capacity=capacity;
    }
    if(p->free_blocks){s->block[s->blocks++]=p->free_block[--p->free_blocks];return 0;}
    if(p->blocks>=SCRATCH_BLOCK_LIMIT){errno=EFBIG;return spill_failed(p,"map spill block");}
    /* Returning blocks must never need memory: keep room for all of them. */
    if(p->blocks==p->free_capacity){
        unsigned capacity=p->free_capacity?p->free_capacity*2u:64u;
        uint16_t *list=realloc(p->free_block,capacity*sizeof *list);
        if(!list){errno=ENOMEM;return spill_failed(p,"map spill block");}
        p->free_block=list;p->free_capacity=capacity;
    }
    s->block[s->blocks++]=(uint16_t)p->blocks++;return 0;
}
/* The stream leaves the spill file; its blocks serve later spills. */
static void blocks_release(Scratch *s)
{
    JgrScratchPool *p=s->pool;
    for(unsigned i=0;i<s->blocks;i++)p->free_block[p->free_blocks++]=s->block[i];
    free(s->block);s->block=NULL;s->blocks=s->block_capacity=0;s->stored=0;
    if(s->disk){s->disk=0;p->spilled--;}
    if(!p->spilled)p->blocks=p->free_blocks=0;
}
/* [at,at+count) rewrites stored bytes or continues them without a gap. The
 * caller advances s->stored once the whole range has been written. */
static int blocks_write(Scratch *s,size_t at,const unsigned char *data,size_t count)
{
    if(count && spill_file(s))return -1;
    while(count){
        size_t index=at/SCRATCH_BLOCK_BYTES,offset=at%SCRATCH_BLOCK_BYTES,n=SCRATCH_BLOCK_BYTES-offset;
        if(n>count)n=count;
        if(index==s->blocks && block_append(s))return -1;
        if(file_write(s->pool,(size_t)s->block[index]*SCRATCH_BLOCK_BYTES+offset,data,n))return -1;
        at+=n;data+=n;count-=n;
    }
    return 0;
}
static int blocks_read(Scratch *s,size_t at,unsigned char *data,size_t count)
{
    while(count){
        size_t index=at/SCRATCH_BLOCK_BYTES,offset=at%SCRATCH_BLOCK_BYTES,n=SCRATCH_BLOCK_BYTES-offset;
        if(n>count)n=count;
        if(file_read(s->pool,(size_t)s->block[index]*SCRATCH_BLOCK_BYTES+offset,data,n))return -1;
        at+=n;data+=n;count-=n;
    }
    return 0;
}
static int spill(Scratch *s)
{
    JgrScratchPool *p=s->pool;int saved=errno;
    /* A bank keeps a write-behind tail of up to one block, at most a quarter
     * of what it held, so later appends reach the card a tail at a time and
     * not once per stdio flush. A stream that spills while it holds little
     * gets the smallest tail for the same reason, where the budget still
     * has room for one. Tails divide a block. */
    size_t tail=SCRATCH_BLOCK_BYTES;
    while(tail>=SCRATCH_TAIL_BYTES && tail>s->capacity/4)tail/=2;
    size_t others=p->allocated-s->capacity;
    if(tail<SCRATCH_TAIL_BYTES)tail=p->budget>others && p->budget-others>=SCRATCH_TAIL_BYTES?SCRATCH_TAIL_BYTES:0;
    /* What stays in the tail leaves the stored part ending on a multiple of
     * it, so later appends stay aligned. A stream that fits its tail gives
     * up the rest of its buffer without touching the card. */
    size_t kept=tail?s->size%tail:0,stored=s->size-kept;
    /* RAM holds the only complete copy until every block is on the card. */
    if(stored && blocks_write(s,0,s->data,stored)){blocks_release(s);return -1;}
    if(tail){
        if(kept && stored)memmove(s->data,s->data+stored,kept);
        unsigned char *data=realloc(s->data,tail);
        if(data){
            p->allocated-=s->capacity;p->allocated+=tail;if(p->allocated>p->peak)p->peak=p->allocated;
            s->data=data;s->capacity=tail;
        }
    }else{
        p->allocated-=s->capacity;free(s->data);s->data=NULL;s->capacity=0;
    }
    s->tail=tail;s->stored=stored;s->disk=1;p->spilled++;p->spills++;errno=saved;return 0;
}
static int grow(Scratch *s,size_t needed)
{
    if(s->disk || needed<=s->capacity)return 0;
    JgrScratchPool *p=s->pool;size_t available;
    for(;;){
        size_t others=p->allocated-s->capacity;
        available=p->budget>others?p->budget-others:0;
#ifdef __PSP__
        /* Count both free malloc chunks and the proven reusable part of the
         * program heap. Kernel free-memory counters exclude that whole heap. */
        if(p->headroom){
            size_t free_bytes=jgr_scratch_heap_available();
            size_t growth=free_bytes>p->headroom?free_bytes-p->headroom:0;
            if(available>s->capacity+growth)available=s->capacity+growth;
        }
#endif
        if(needed<=available)break;
        /* Release optional source snapshots before sacrificing resident
         * output. This also covers growth within one large geometry row. */
        if(reclaim_optional(p))continue;
        /* Keep small, frequently indexed tables resident. Spill the largest
         * unpinned stream, which is normally a vertex/pixel/raw output bank. */
        Scratch *victim=s;
        for(Scratch *candidate=p->first_stream;candidate;candidate=candidate->next)
            if(!candidate->disk && !candidate->views && candidate->capacity>victim->capacity)victim=candidate;
        if(victim==s || !victim->capacity)return spill(s);
        if(spill(victim))return -1;
    }
    size_t capacity=s->capacity?s->capacity:4096;
    /* Large banks grow by 64 KiB instead of doubling into a mostly empty
     * multi-megabyte allocation. Small indexed tables retain geometric growth. */
    if(needed>1024u*1024u)capacity=(needed+65535u)&~(size_t)65535u;
    else while(capacity<needed && capacity<=(size_t)INT_MAX/2)capacity*=2;
    if(capacity<needed)capacity=needed;
    if(capacity>available)capacity=available;
    unsigned char *data=realloc(s->data,capacity);
    while(!data && reclaim_optional(p))data=realloc(s->data,capacity);
    if(!data)return spill(s);
    p->allocated+=capacity-s->capacity;if(p->allocated>p->peak)p->peak=p->allocated;
    s->data=data;s->capacity=capacity;return 0;
}
static int ahead_read(Scratch *s,char *data,size_t count,ScratchCache *cache)
{
    size_t offset=s->position-cache->ahead_at,available=cache->ahead_count-offset;
    if(count>available)count=available;
    memcpy(data,cache->ahead+offset,count);s->position+=count;return (int)count;
}
static int cached_read(Scratch *s,char *data,size_t count,ScratchCache *cache)
{
    if(cache->ahead_owner==s && s->position>=cache->ahead_at && s->position-cache->ahead_at<cache->ahead_count)
        return ahead_read(s,data,count,cache);
    ScratchPage *page=NULL;
    for(unsigned i=0;i<SCRATCH_PAGE_COUNT;i++){
        ScratchPage *candidate=cache->page+i;
        if(candidate->owner==s && s->position>=candidate->at &&
           s->position-candidate->at<candidate->count){page=candidate;break;}
    }
    if(!page){
        size_t at=s->position&~(size_t)(SCRATCH_PAGE_BYTES-1u);
        /* A third page in a row: this stream is being read in order, not
         * by index. Fetch the rest of its block with one call. */
        cache->run=cache->last==s && at==cache->last_at+SCRATCH_PAGE_BYTES?cache->run+1:0;
        int ordered=cache->run>=2;
        cache->last=s;cache->last_at=at;
        if(ordered && cache->has_ahead){
            size_t n=s->stored-at,block=SCRATCH_BLOCK_BYTES-at%SCRATCH_BLOCK_BYTES;
            if(n>block)n=block;
            cache->ahead_owner=NULL;
            if(blocks_read(s,at,cache->ahead,n))return -1;
            cache->ahead_owner=s;cache->ahead_at=at;cache->ahead_count=n;
            cache->last_at=at+n-SCRATCH_PAGE_BYTES;
            return ahead_read(s,data,count,cache);
        }
        page=cache->page;
        for(unsigned i=0;i<SCRATCH_PAGE_COUNT;i++){
            ScratchPage *candidate=cache->page+i;
            if(!candidate->owner){page=candidate;break;}
            if(candidate->age<page->age)page=candidate;
        }
        page->owner=NULL;
        size_t n=s->stored-at;
        if(n>SCRATCH_PAGE_BYTES)n=SCRATCH_PAGE_BYTES;
        if(blocks_read(s,at,page->data,n))return -1;
        page->at=at;page->count=n;page->owner=s;
    }
    size_t available=page->count-(s->position-page->at);if(count>available)count=available;
    memcpy(data,page->data+(s->position-page->at),count);s->position+=count;
    if(++cache->clock==0){for(unsigned i=0;i<SCRATCH_PAGE_COUNT;i++)cache->page[i].age=0;cache->clock=1;}
    page->age=cache->clock;return (int)count;
}
static int scratch_read(void *cookie,char *data,int bytes)
{
    Scratch *s=cookie;if(bytes<0){errno=EINVAL;return -1;}
    size_t count=(size_t)bytes;if(s->position>=s->size)return 0;
    if(!count)return 0;
    if(count>s->size-s->position)count=s->size-s->position;
    if(s->disk){
        /* The newest bytes of a spilled stream have not reached the card. */
        if(s->position>=s->stored){
            memcpy(data,s->data+(s->position-s->stored),count);
            s->position+=count;return (int)count;
        }
        if(count>s->stored-s->position)count=s->stored-s->position;
        /* Small indexed reads otherwise reread a stdio buffer after every
         * seek. Cache their backing pages across all streams of the spill
         * file. Bulk reads bypass this cache. */
        if(count<=SCRATCH_PAGE_BYTES){
            if(!s->pool->read_cache && !s->pool->read_cache_failed){
                s->pool->read_cache=cache_new();
                if(!s->pool->read_cache)s->pool->read_cache_failed=1;
            }
            if(s->pool->read_cache)return cached_read(s,data,count,s->pool->read_cache);
        }
        if(blocks_read(s,s->position,(unsigned char *)data,count))return -1;
        s->position+=count;return (int)count;
    }
    if(count)memcpy(data,s->data+s->position,count);
    s->position+=count;return (int)count;
}
static int tail_flush(Scratch *s)
{
    size_t held=s->size-s->stored;
    if(held && blocks_write(s,s->stored,s->data,held))return -1;
    s->stored=s->size;return 0;
}
/* Hand a spilled stream's tail back to the heap. Its bytes go to the card
 * first; on failure the tail stays, as the only copy of them. */
static int tail_release(Scratch *s)
{
    if(!s->disk || !s->capacity)return 0;
    if(tail_flush(s))return -1;
    s->pool->allocated-=s->capacity;free(s->data);s->data=NULL;s->capacity=0;return 1;
}
static void tail_acquire(Scratch *s)
{
    JgrScratchPool *p=s->pool;
    if(!s->tail || p->budget<=p->allocated || p->budget-p->allocated<s->tail)return;
    int saved=errno;unsigned char *data=malloc(s->tail);errno=saved;
    if(!data)return;
    s->data=data;s->capacity=s->tail;
    p->allocated+=s->tail;if(p->allocated>p->peak)p->peak=p->allocated;
}
/* Write at s->position, which is not beyond s->size. Appends collect in the
 * tail and reach the card when the stored part would end on a multiple of
 * the tail's size, which is when it is full unless it was taken back in
 * between. A stream without a tail writes through. Rewrites of stored bytes
 * go to their blocks directly. */
static int spilled_write(Scratch *s,const unsigned char *data,size_t count)
{
    size_t at=s->position;
    if(at<s->stored){
        size_t n=s->stored-at;if(n>count)n=count;
        if(blocks_write(s,at,data,n))return -1;
        at+=n;data+=n;count-=n;
    }
    while(count){
        if(!s->capacity)tail_acquire(s);
        if(!s->capacity){
            if(blocks_write(s,at,data,count))return -1;
            at+=count;count=0;if(at>s->size)s->size=at;
            s->stored=s->size;break;
        }
        size_t offset=at-s->stored,room=s->capacity-s->stored%s->capacity;
        if(!offset && at==s->size && count>=room){
            /* Nothing is waiting: whole tails go as they are. */
            size_t n=room+(count-room)/s->capacity*s->capacity;
            if(blocks_write(s,at,data,n))return -1;
            at+=n;data+=n;count-=n;s->size=s->stored=at;
        }else if(offset<room){
            size_t n=room-offset;if(n>count)n=count;
            memcpy(s->data+offset,data,n);at+=n;data+=n;count-=n;
            if(at>s->size)s->size=at;
        }else if(tail_flush(s))return -1;
    }
    return 0;
}
static int scratch_write(void *cookie,const char *data,int bytes)
{
    Scratch *s=cookie;if(bytes<0 || (size_t)bytes>(size_t)INT_MAX-s->position){errno=EFBIG;return -1;}
    if(s->views){errno=EBUSY;return -1;}
    size_t count=(size_t)bytes,end=s->position+count;if(!count)return 0;
    if(grow(s,end))return -1;
    invalidate(s,s->position,end);
    if(s->disk){
        if(s->position>s->size){
            static const unsigned char zero[1024];size_t target=s->position;
            while(s->size<target){
                size_t n=target-s->size;if(n>sizeof zero)n=sizeof zero;
                s->position=s->size;
                if(spilled_write(s,zero,n)){s->position=target;return -1;}
            }
            s->position=target;
        }
        if(spilled_write(s,(const unsigned char *)data,count))return -1;
    }else{
        if(s->position>s->size)memset(s->data+s->size,0,s->position-s->size);
        memcpy(s->data+s->position,data,count);
    }
    s->position=end;if(end>s->size)s->size=end;return bytes;
}
static int64_t scratch_seek(void *cookie,int64_t offset,int whence)
{
    Scratch *s=cookie;int64_t base=whence==SEEK_SET?0:whence==SEEK_CUR?(int64_t)s->position:whence==SEEK_END?(int64_t)s->size:-1;
    if(base<0 || offset<-base || offset>INT_MAX-base){errno=EINVAL;return -1;}
    s->position=(size_t)(base+offset);return (int64_t)s->position;
}
static int scratch_close(void *cookie)
{
    Scratch *s=cookie;JgrScratchPool *p=s->pool;int result=0,error=0;
    invalidate(s,0,SIZE_MAX);
    blocks_release(s);
    Scratch *previous=NULL,*current=p->first_stream;
    while(current && current!=s){previous=current;current=current->next;}
    if(current){if(previous)previous->next=s->next;else p->first_stream=s->next;}
    p->allocated-=s->capacity;
    if(--p->streams==0){
        cache_free(p);
        if(spill_end(p,s->discard)){result=-1;error=errno;}
    }
    free(s->data);free(s);if(result)errno=error;return result;
}
/* What the pool holds only to save card calls goes back to the heap. */
static int settle(JgrScratchPool *p)
{
    int released=p->read_cache!=NULL,saved=errno;
    cache_free(p);
    for(Scratch *s=p->first_stream;s;s=s->next)if(tail_release(s)>0)released=1;
    errno=saved;return released;
}
void jgr_scratch_settle(void){(void)settle(&shared_pool);}
int jgr_scratch_relieve(void)
{
    JgrScratchPool *p=&shared_pool;int released=settle(p),saved=errno;
    while(reclaim_optional(p))released=1;
    /* Bytes a stream's public FILE still buffers arrive later, as appends
     * to its spilled form. A viewed stream has lent its memory out. */
    for(Scratch *s=p->first_stream;s;s=s->next)
        if(!s->disk && !s->views && s->capacity && !spill(s)){released=1;(void)tail_release(s);}
    errno=saved;return released;
}
static Scratch *find_stream(JgrScratchPool *pool,FILE *file)
{
    if(pool && file)for(Scratch *s=pool->first_stream;s;s=s->next)if(s->stream==file)return s;
    errno=EINVAL;return NULL;
}
int jgr_scratch_discard(JgrScratchPool *pool,FILE *file)
{
    Scratch *s=find_stream(pool,file);if(!s)return -1;
    if(s->views){errno=EBUSY;return -1;}
    /* fclose can perform the first spill while flushing its public buffer.
     * Let the close callback decide what to report after the last flush. */
    s->discard=1;
    int result=fflush(file),error=errno;
    if(fclose(file) && !result){result=-1;error=errno;}
    if(result)errno=error;
    return result;
}
int jgr_scratch_reset(JgrScratchPool *pool,FILE *file)
{
    Scratch *s=find_stream(pool,file);if(!s)return -1;
    if(s->views){errno=EBUSY;return -1;}
    if(fflush(file) || fseek(file,0,SEEK_SET))return -1;
    invalidate(s,0,SIZE_MAX);
    blocks_release(s);
    pool->allocated-=s->capacity;free(s->data);s->data=NULL;
    s->capacity=s->size=s->position=s->tail=0;clearerr(file);return 0;
}
const void *jgr_scratch_view(JgrScratchPool *pool,FILE *file,size_t *size)
{
    Scratch *s=find_stream(pool,file);if(!s || !size){errno=EINVAL;return NULL;}
    *size=0;if(fflush(file))return NULL;
    if(s->disk || !s->data){errno=0;return NULL;}
    s->views++;*size=s->size;return s->data;
}
void jgr_scratch_unview(JgrScratchPool *pool,FILE *file)
{Scratch *s=find_stream(pool,file);if(s && s->views)s->views--;}
#if defined(__linux__) || defined(__EMSCRIPTEN__)
static ssize_t cookie_read(void *s,char *p,size_t n){return scratch_read(s,p,n>INT_MAX?INT_MAX:(int)n);}
static ssize_t cookie_write(void *s,const char *p,size_t n)
{
    int result=scratch_write(s,p,n>INT_MAX?INT_MAX:(int)n);
#ifdef __EMSCRIPTEN__
    /* Musl marks a cookie stream failed only for a negative write result. */
    return result;
#else
    return result<0?0:result;
#endif
}
static int cookie_seek(void *s,int64_t *offset,int whence)
{int64_t result=scratch_seek(s,*offset,whence);if(result<0)return -1;*offset=result;return 0;}
#else
static fpos_t cookie_seek(void *s,fpos_t offset,int whence)
{return (fpos_t)scratch_seek(s,(int64_t)offset,whence);}
#endif
FILE *jgr_scratch_open(JgrScratchPool *pool,const char *path)
{
    if(!pool || !path || !*path || strlen(path)>1023){errno=EINVAL;return NULL;}
    Scratch *s=calloc(1,sizeof *s+strlen(path)+1);if(!s)return NULL;
    s->pool=pool;strcpy(s->path,path);
#if defined(__linux__) || defined(__EMSCRIPTEN__)
    JgrCookieFunctions functions={cookie_read,cookie_write,cookie_seek,scratch_close};
    FILE *file=jgr_cookie_open(s,"w+",functions);
#else
    FILE *file=funopen(s,scratch_read,scratch_write,cookie_seek,scratch_close);
#endif
    if(!file)free(s);else {s->stream=file;s->next=pool->first_stream;pool->first_stream=s;pool->streams++;}
    return file;
}
