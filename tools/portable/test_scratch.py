"""Exercise setup scratch streams in RAM, in the shared spill file, and under a one-file limit."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DRIVER = r'''
#include "portable_scratch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#include <assert.h>
static FILE *files[32];static unsigned opened,maximum,limit;
static unsigned reads,seeks,fail_seek,metadata_checks,removes,fail_close,fail_remove;static size_t read_bytes;
static unsigned fail_write,short_write_hits,writes;static size_t written_bytes;
static size_t largest_write,smallest_write,retry_request;
int lstat(const char *p,struct stat *s){int (*fn)(const char*,struct stat*)=dlsym(RTLD_NEXT,"lstat");metadata_checks++;return fn(p,s);}
int remove(const char *p){int (*fn)(const char*)=dlsym(RTLD_NEXT,"remove");removes++;if(fail_remove){fail_remove=0;errno=EACCES;return -1;}return fn(p);}

static int backing(FILE *f){for(unsigned i=0;i<32;i++)if(files[i]==f)return 1;return 0;}
size_t fwrite(const void *data,size_t size,size_t count,FILE *f){
 size_t (*system_fwrite)(const void *,size_t,size_t,FILE *)=dlsym(RTLD_NEXT,"fwrite");
 if(backing(f)){
  if(size*count>largest_write)largest_write=size*count;
  written_bytes+=size*count;
  if(!writes++ || size*count<smallest_write)smallest_write=size*count;
  if(fail_write==1){fail_write=0;size_t n=system_fwrite(data,size,count/2,f);errno=EIO;return n;}
  if(fail_write==2){
   if(!short_write_hits++){size_t n=system_fwrite(data,size,count/2,f);errno=0;return n;}
   retry_request=size*count;fail_write=0;
  }
  if(fail_write==3){short_write_hits++;errno=0;return 0;}
 }
 return system_fwrite(data,size,count,f);
}
size_t fread(void *data,size_t size,size_t count,FILE *f){
 size_t (*system_fread)(void *,size_t,size_t,FILE *)=dlsym(RTLD_NEXT,"fread");
 if(backing(f)){reads++;read_bytes+=size*count;}return system_fread(data,size,count,f);
}
int fseek(FILE *f,long at,int whence){
 int (*system_fseek)(FILE *,long,int)=dlsym(RTLD_NEXT,"fseek");
 if(backing(f)){seeks++;if(fail_seek){fail_seek=0;errno=EIO;return -1;}}
 return system_fseek(f,at,whence);
}
FILE *fopen(const char *name,const char *mode){
 if(limit && opened>=limit){errno=EMFILE;return NULL;}
 FILE *(*system_fopen)(const char *,const char *)=dlsym(RTLD_NEXT,"fopen");
 FILE *f=system_fopen(name,mode);if(f){for(unsigned i=0;i<32;i++)if(!files[i]){files[i]=f;break;}opened++;if(opened>maximum)maximum=opened;}return f;
}
int fclose(FILE *f){
 int (*system_fclose)(FILE *)=dlsym(RTLD_NEXT,"fclose");
 int disk=backing(f);
 for(unsigned i=0;i<32;i++)if(files[i]==f){files[i]=NULL;opened--;break;}
 int result=system_fclose(f);if(disk && fail_close){fail_close=0;errno=EIO;return -1;}return result;
}
static FILE *stream(JgrScratchPool *p,const char *folder,unsigned i){
 char path[1024];snprintf(path,sizeof path,"%s/scratch-%02u.tmp",folder,i);return jgr_scratch_open(p,path);
}
static const char *spill_path(const char *folder){
 static char path[1024];snprintf(path,sizeof path,"%s/" JGR_SCRATCH_SPILL_FILE,folder);return path;
}
static long spill_bytes(const char *folder){struct stat st;return stat(spill_path(folder),&st)?-1:(long)st.st_size;}
static int cache_test(const char *folder){
 JgrScratchPool p;jgr_scratch_init(&p,0);FILE *f[6];unsigned char data[16384],out[16384];limit=4;
 for(unsigned i=0;i<6;i++){
  f[i]=stream(&p,folder,i);if(!f[i])return 20;
  for(unsigned k=0;k<sizeof data;k++)data[k]=(unsigned char)(i*17+k*3);
  if(fwrite(data,1,sizeof data,f[i])!=sizeof data||fflush(f[i]))return 21;
 }
 reads=seeks=0;read_bytes=0;
 for(unsigned round=0;round<100;round++)for(unsigned i=0;i<6;i++)for(unsigned page=0;page<2;page++){
  unsigned at=page*4096+((round*17)%3000);
  if(fseek(f[i],at,SEEK_SET)||fread(out,1,24,f[i])!=24)return 22;
  for(unsigned k=0;k<24;k++)if(out[k]!=(unsigned char)(i*17+(at+k)*3))return 23;
 }
 unsigned cached_reads=reads;size_t cached_bytes=read_bytes;
 if(cached_reads>16||cached_bytes>65536||!p.read_cache)return 24;
 /* Twenty-four distinct pages force eviction from the sixteen-page cache. */
 for(unsigned round=0;round<3;round++)for(unsigned page=0;page<4;page++)for(unsigned i=0;i<6;i++){
  unsigned at=page*4096+3100;
  if(fseek(f[i],at,SEEK_SET)||fread(out,1,24,f[i])!=24)return 35;
  for(unsigned k=0;k<24;k++)if(out[k]!=(unsigned char)(i*17+(at+k)*3))return 36;
 }
 /* Rewrites overlapping two cached pages must invalidate both. */
 if(fseek(f[0],4000,SEEK_SET)||fread(out,1,200,f[0])!=200||
    fseek(f[0],4090,SEEK_SET)||fwrite("abcdefghijklmnopqrst",1,20,f[0])!=20||fflush(f[0])||
    fseek(f[0],4000,SEEK_SET)||fread(out,1,200,f[0])!=200||memcmp(out+90,"abcdefghijklmnopqrst",20))return 25;
 /* A backing seek failure cannot be masked by an old cache page. */
 for(unsigned k=0;k<24;k++)data[k]=(unsigned char)((13000+k)*3);
 if(fseek(f[0],13000,SEEK_SET)||fwrite(data,1,24,f[0])!=24||fflush(f[0]))return 37;
 fail_seek=1;if(fseek(f[0],13000,SEEK_SET)||fread(out,1,24,f[0])!=0||!ferror(f[0])||errno!=EIO)return 26;
 clearerr(f[0]);if(fseek(f[0],13000,SEEK_SET)||fread(out,1,24,f[0])!=24)return 27;
 for(unsigned k=0;k<24;k++)if(out[k]!=(unsigned char)((13000+k)*3))return 28;
 if(jgr_scratch_reset(&p,f[0])||ftell(f[0])!=0||fread(out,1,1,f[0])!=0||!feof(f[0]))return 29;
 if(fseek(f[0],9000,SEEK_SET)||fwrite("reset",1,5,f[0])!=5||fflush(f[0])||fseek(f[0],0,SEEK_SET)||fread(out,1,9005,f[0])!=9005)return 30;
 for(unsigned k=0;k<9000;k++)if(out[k])return 31;
 if(memcmp(out+9000,"reset",5))return 32;
 for(unsigned i=0;i<6;i++)if(fclose(f[i]))return 33;
 if(p.read_cache||p.first_stream||p.streams||p.allocated||opened||p.file||p.path)return 34;
 if(!access(spill_path(folder),F_OK))return 38;
 printf("{\"reads\":%u,\"read_bytes\":%zu,\"open_max\":%u}\n",cached_reads,cached_bytes,maximum);return 0;
}
static int views_test(const char *folder){
 JgrScratchPool p;jgr_scratch_init(&p,32768);unsigned char data[24576];memset(data,53,sizeof data);size_t bytes=0;
 FILE *a=stream(&p,folder,0),*b=stream(&p,folder,1),*c=stream(&p,folder,2);if(!a||!b||!c)return 40;
 if(fwrite(data,1,sizeof data,a)!=sizeof data)return 41;
 const unsigned char *view=jgr_scratch_view(&p,a,&bytes);if(!view||bytes!=sizeof data)return 42;
 if(jgr_scratch_reset(&p,a)==0||errno!=EBUSY)return 43;
 if(jgr_scratch_discard(&p,a)==0||errno!=EBUSY)return 43;
 if(fwrite(data,1,8192,b)!=8192||fflush(b)||jgr_scratch_view(&p,b,&bytes))return 44;
 if(memcmp(view,data,sizeof data))return 45;
 jgr_scratch_unview(&p,a);
 /* Once unpinned, the large bank spills before this small indexed table.
    It keeps the smallest tail, 16 KiB, for later appends. */
 if(fwrite(data,1,4096,c)!=4096||fflush(c)||p.allocated!=4096+16384||p.spills!=2)return 46;
 view=jgr_scratch_view(&p,c,&bytes);if(!view||bytes!=4096||memcmp(view,data,4096))return 47;
 jgr_scratch_unview(&p,c);
 if(jgr_scratch_view(&p,a,&bytes)||jgr_scratch_reset(&p,a)||jgr_scratch_reset(&p,c)||p.allocated)return 48;
 if(fclose(a)||fclose(b)||fclose(c)||p.read_cache||p.first_stream||p.streams||opened)return 49;
 printf("{\"spills\":%u,\"peak\":%zu}\n",p.spills,p.peak);return 0;
}
static int phase_test(const char *folder){
 if(jgr_scratch_setup_phase(0))return 50;
 JgrScratchPool *p=jgr_scratch_begin();if(!p||p->budget!=18u*1024u*1024u||p->headroom!=6u*1024u*1024u)return 51;
 if(jgr_scratch_setup_phase(3)==0||errno!=EBUSY||jgr_scratch_begin()!=p||jgr_scratch_end())return 52;
 FILE *f=stream(p,folder,0);if(!f||jgr_scratch_end()==0||errno!=EBUSY)return 53;
 if(jgr_scratch_setup_phase(3)==0||errno!=EBUSY||jgr_scratch_begin())return 54;
 if(fclose(f)||jgr_scratch_setup_phase(3))return 55;
 p=jgr_scratch_begin();if(!p||p->budget!=JGR_SCRATCH_DEFAULT_BUDGET||p->headroom||jgr_scratch_end())return 56;
 if(jgr_scratch_setup_phase(5)==0||errno!=EINVAL||jgr_scratch_setup_phase(4))return 57;
 p=jgr_scratch_begin();if(!p||p->budget!=18u*1024u*1024u||jgr_scratch_end())return 58;
 printf("{\"normal_budget\":%zu}\n",p->budget);return 0;
}
static int lazy_test(const char *folder){
 char target[1024],bad[3][1024],spill[3][1024],owned[1024],name[1024];
 snprintf(target,sizeof target,"%s/victim",folder);
 FILE *f=fopen(target,"wb");if(!f||fwrite("keep",1,4,f)!=4||fclose(f))return 60;
 for(unsigned i=0;i<3;i++){
  snprintf(bad[i],sizeof bad[i],"%s/bad%u",folder,i);if(mkdir(bad[i],0700))return 60;
  snprintf(spill[i],sizeof spill[i],"%s",spill_path(bad[i]));
 }
 if(symlink(target,spill[0])||mkdir(spill[1],0700)||mkfifo(spill[2],0600))return 60;
 snprintf(owned,sizeof owned,"%s/owned",folder);if(mkdir(owned,0700))return 60;
 /* A stream that stays in RAM never looks at the disk: neither its private
    path nor the spill file beside it, even in a directory that is missing. */
 unsigned old_checks=metadata_checks,old_removes=removes;JgrScratchPool p;jgr_scratch_init(&p,16384);
 snprintf(name,sizeof name,"%s/missing/stream.tmp",folder);
 f=jgr_scratch_open(&p,name);if(!f||fwrite("memory",1,6,f)!=6||jgr_scratch_discard(&p,f))return 61;
 if(metadata_checks!=old_checks||removes!=old_removes||p.spills||opened)return 62;
 /* Only the first spill inspects the spill file's name. A symlink, directory
    or FIFO there is refused without opening or deleting it. */
 for(unsigned i=0;i<3;i++){
  jgr_scratch_init(&p,0);f=stream(&p,bad[i],0);if(!f)return 63;
  if(fwrite("bad",1,3,f)!=3||fflush(f)==0||errno!=EINVAL)return 64;
  if(!p.failure||strcmp(p.failure,"check spill file")||p.failure_error!=EINVAL)return 64;
  clearerr(f);if(jgr_scratch_discard(&p,f)==0||errno!=EINVAL||p.opens||opened||removes!=old_removes)return 65;
 }
 f=fopen(target,"rb");char value[4];if(!f||fread(value,1,4,f)!=4||memcmp(value,"keep",4)||fclose(f))return 66;
 /* A stale regular spill file is replaced. The stream's own name is never
    created, and the spill file goes with the pool's last stream even when a
    reset has brought that stream back into RAM. */
 f=fopen(spill_path(owned),"wb");if(!f||fwrite("old",1,3,f)!=3||fclose(f))return 67;
 jgr_scratch_init(&p,0);f=stream(&p,owned,0);
 if(!f||fwrite("new",1,3,f)!=3||fflush(f)||p.opens!=1||spill_bytes(owned)!=3||jgr_scratch_reset(&p,f))return 68;
 snprintf(name,sizeof name,"%s/scratch-00.tmp",owned);if(!access(name,F_OK))return 68;
 p.budget=8192;if(fwrite("ram",1,3,f)!=3||jgr_scratch_discard(&p,f)||access(spill_path(owned),F_OK)==0)return 69;
 /* fclose's flush can perform the first spill; cleanup still covers it. */
 jgr_scratch_init(&p,0);f=stream(&p,owned,0);if(!f||fwrite("buffered",1,8,f)!=8||p.spills)return 70;
 if(jgr_scratch_discard(&p,f)||access(spill_path(owned),F_OK)==0||p.opens!=1)return 71;
 /* Preserve the first close error when deletion also fails. */
 f=stream(&p,owned,0);if(!f||fwrite("failure",1,7,f)!=7||fflush(f))return 72;
 fail_close=fail_remove=1;if(jgr_scratch_discard(&p,f)==0||errno!=EIO||opened||p.streams)return 73;
 if(remove(spill_path(owned)))return 74;
 f=stream(&p,owned,0);if(!f||fwrite("remove",1,6,f)!=6||fflush(f))return 75;
 fail_remove=1;if(jgr_scratch_discard(&p,f)==0||errno!=EACCES||opened||p.streams)return 76;
 if(remove(spill_path(owned)))return 77;
 /* Plain fclose releases the same storage and tolerates a spill file that
    could not be removed: the next setup run reclaims it by name. */
 f=stream(&p,owned,0);if(!f||fwrite("plain",1,5,f)!=5||fflush(f))return 78;
 fail_remove=1;if(fclose(f)||opened||p.streams||p.file||p.path)return 79;
 if(remove(spill_path(owned)))return 80;
 f=stream(&p,owned,0);if(!f||fwrite("plain",1,5,f)!=5||fflush(f)||fclose(f)||!access(spill_path(owned),F_OK))return 81;
 printf("{\"ram_path_operations\":0,\"rejected_types\":3,\"close_and_remove_errors_preserved\":true}\n");return 0;
}
typedef struct {JgrScratchPool *pool;unsigned calls;size_t restore;} ReclaimCheck;
static void reclaim_check(void *context){
 ReclaimCheck *check=context;check->calls++;check->pool->budget+=check->restore;
 JgrScratchReclaim recursive={0};assert(jgr_scratch_reclaim_begin(check->pool,&recursive,reclaim_check,context));
 errno=EDOM;
}
static int reclaim_test(const char *folder){
 JgrScratchPool pool;jgr_scratch_init(&pool,0);JgrScratchReclaim outer={0},inner={0};
 ReclaimCheck a={&pool,0,0},b={&pool,0,16384};
 assert(jgr_scratch_reclaim_begin(NULL,&outer,reclaim_check,&a));
 assert(!jgr_scratch_reclaim_begin(&pool,&outer,reclaim_check,&a));
 assert(jgr_scratch_reclaim_begin(&pool,&outer,reclaim_check,&a));
 assert(!jgr_scratch_reclaim_begin(&pool,&inner,reclaim_check,&b));
 assert(jgr_scratch_reclaim_end(&outer)&&errno==EBUSY);
 FILE *f=stream(&pool,folder,0);assert(f);assert(!setvbuf(f,NULL,_IONBF,0));
 unsigned char data[12000],out[12000];memset(data,93,sizeof data);errno=ERANGE;
 assert(fwrite(data,1,sizeof data,f)==sizeof data&&!fflush(f));assert(errno==ERANGE);
 assert(!inner.pool&&pool.reclaim==&outer&&b.calls==1&&!a.calls&&!pool.spills&&!pool.opens);
 rewind(f);assert(fread(out,1,sizeof out,f)==sizeof out&&!memcmp(data,out,sizeof out));
 assert(!jgr_scratch_reclaim_end(&outer)&&!pool.reclaim);
 assert(!jgr_scratch_discard(&pool,f));
 /* A consumed no-op callback runs once, then the ordinary spill remains. */
 jgr_scratch_init(&pool,0);a.calls=0;
 assert(!jgr_scratch_reclaim_begin(&pool,&outer,reclaim_check,&a));
 f=stream(&pool,folder,0);assert(f);
 assert(fwrite(data,1,sizeof data,f)==sizeof data&&!fflush(f));
 assert(a.calls==1&&!outer.pool&&!pool.reclaim&&pool.spills==1);
 assert(!jgr_scratch_discard(&pool,f));
 printf("{\"callback_before_spill\":true,\"nested_scope_restored\":true}\n");return 0;
}
static int partial_write_test(const char *folder){
 JgrScratchPool pool;static unsigned char data[40960],out[40960];memset(data,71,sizeof data);
 jgr_scratch_init(&pool,65536);FILE *a=stream(&pool,folder,0),*b=stream(&pool,folder,1);assert(a&&b);
 assert(!setvbuf(a,NULL,_IONBF,0)&&!setvbuf(b,NULL,_IONBF,0));
 /* The larger stream is the one to leave RAM, and more than its tail holds. */
 assert(fwrite(data,1,sizeof data,a)==sizeof data);fail_write=1;
 assert(fwrite(data,1,32768,b)!=32768&&ferror(b)&&errno==EIO);
 /* A partial spill must not release or replace the only complete RAM copy. */
 size_t bytes=0;const void *view=jgr_scratch_view(&pool,a,&bytes);
 assert(view&&bytes==sizeof data&&!memcmp(view,data,sizeof data)&&pool.allocated==65536&&!pool.spills);
 jgr_scratch_unview(&pool,a);clearerr(b);
 assert(!fseek(a,0,SEEK_SET)&&fread(out,1,sizeof out,a)==sizeof out&&!memcmp(out,data,sizeof out));
 assert(!jgr_scratch_discard(&pool,b)&&!jgr_scratch_discard(&pool,a));
 const char *path=spill_path(folder);assert(access(path,F_OK)&&errno==ENOENT);
 assert(!pool.streams&&!pool.allocated&&!pool.first_stream&&!pool.read_cache&&!opened);
 /* An existing disk stream may contain a partial append after failure; its
  * unpublished backing file must still be discarded completely. */
 jgr_scratch_init(&pool,0);a=stream(&pool,folder,0);assert(a&&!setvbuf(a,NULL,_IONBF,0));
 assert(fwrite(data,1,4096,a)==4096);fail_write=1;
 assert(fwrite(data,1,1024,a)!=1024&&ferror(a)&&errno==EIO);clearerr(a);
 assert(!jgr_scratch_discard(&pool,a)&&access(path,F_OK)&&errno==ENOENT);
 assert(!pool.streams&&!pool.allocated&&!pool.first_stream&&!pool.read_cache&&!opened);
 printf("{\"failed_spill_keeps_ram\":true,\"partial_backing_removed\":true}\n");return 0;
}
static int large_spill_test(const char *folder){
 static unsigned char input[192*1024+5],actual[sizeof input];
 for(unsigned i=0;i<sizeof input;i++)input[i]=(unsigned char)(73*i+(i>>8)+17*(i>>16));
 for(unsigned mode=2;mode<=3;mode++){
  JgrScratchPool pool;jgr_scratch_init(&pool,sizeof input);
  FILE *a=stream(&pool,folder,0),*b=stream(&pool,folder,1);assert(a&&b);
  assert(!setvbuf(a,NULL,_IONBF,0)&&!setvbuf(b,NULL,_IONBF,0));
  assert(fwrite(input,1,sizeof input,a)==sizeof input&&!pool.spills);
  largest_write=retry_request=short_write_hits=0;fail_write=mode;errno=ENOENT;
  size_t n=fwrite(input,1,4096,b);int error=errno;fail_write=0;
  assert(largest_write==65536&&short_write_hits==2);
  if(mode==2){
   assert(n==4096&&!ferror(b)&&pool.spills==1&&retry_request==32768);
  }else{
   assert(n!=4096&&ferror(b)&&error==EIO&&!pool.spills);
  }
  assert(!fseek(a,0,SEEK_SET)&&fread(actual,1,sizeof actual,a)==sizeof actual);
  assert(!memcmp(actual,input,sizeof input));
  assert(!jgr_scratch_discard(&pool,a)&&!jgr_scratch_discard(&pool,b));
  assert(!pool.streams&&!opened);
 }
 printf("{\"bounded_bytes\":65536,\"partial_suffix_recovered\":true,\"zero_stopped\":true}\n");return 0;
}
static unsigned char tail_value(unsigned stream,size_t at){return (unsigned char)(stream*29u+at*7u+(at>>9)*13u+(at>>17)*5u);}
static void tail_fill(unsigned char *out,unsigned stream,size_t at,size_t count){for(size_t i=0;i<count;i++)out[i]=tail_value(stream,at+i);}
static int tail_check(FILE *f,unsigned stream,size_t at,size_t count){
 static unsigned char got[140000];assert(count<=sizeof got);
 if(fseek(f,(long)at,SEEK_SET)||fread(got,1,count,f)!=count)return 1;
 for(size_t i=0;i<count;i++)if(got[i]!=tail_value(stream,at+i))return 1;
 return 0;
}
/* Three 600 KiB banks share a 1 MiB pool. The spilled ones keep a one-block
   tail, so interleaved small appends reach the card as whole 64 KiB blocks. */
static int tail_test(const char *folder){
 enum {STREAMS=3,STEP=700,BYTES=600*1024};
 JgrScratchPool pool;jgr_scratch_init(&pool,1024*1024);FILE *f[STREAMS];static unsigned char data[70000];
 for(unsigned i=0;i<STREAMS;i++){f[i]=stream(&pool,folder,i);assert(f[i]);}
 writes=0;largest_write=smallest_write=0;written_bytes=0;
 for(size_t at=0;at<BYTES;at+=STEP)for(unsigned i=0;i<STREAMS;i++){
  size_t n=BYTES-at<STEP?BYTES-at:STEP;tail_fill(data,i,at,n);
  assert(fwrite(data,1,n,f[i])==n);
 }
 for(unsigned i=0;i<STREAMS;i++)assert(!fflush(f[i]));
 unsigned append_writes=writes;size_t append_smallest=smallest_write,append_largest=largest_write;
 assert(pool.spills>=1&&pool.spills<STREAMS&&pool.opens==1&&maximum==1&&pool.peak<=pool.budget);
 /* Only whole blocks were written, and nothing was written twice. */
 assert(append_smallest==65536&&append_largest==65536);
 assert(append_writes<=(unsigned)(STREAMS*BYTES/65536));
 assert(written_bytes==(size_t)append_writes*65536&&spill_bytes(folder)==(long)written_bytes);
 for(unsigned i=0;i<STREAMS;i++){
  assert(!fseek(f[i],0,SEEK_END)&&ftell(f[i])==BYTES);
  /* Across a block boundary, across the stored/tail boundary, and the end. */
  assert(!tail_check(f[i],i,65536-300,600));
  assert(!tail_check(f[i],i,BYTES-70000,70000));
  assert(!tail_check(f[i],i,0,4096)&&!tail_check(f[i],i,300000,65536+17));
 }
 /* Rewrites reach stored blocks and the tail alike; an append across the
    old end and a hole behind it stay exact. */
 for(unsigned i=0;i<STREAMS;i++){
  memset(data,0xa5,1000);
  assert(!fseek(f[i],131000,SEEK_SET)&&fwrite(data,1,1000,f[i])==1000);
  assert(!fseek(f[i],BYTES-500,SEEK_SET)&&fwrite(data,1,1000,f[i])==1000);
  assert(!fseek(f[i],BYTES+200000,SEEK_SET)&&fwrite(data,1,1000,f[i])==1000&&!fflush(f[i]));
  static unsigned char got[2000];
  assert(!fseek(f[i],130500,SEEK_SET)&&fread(got,1,2000,f[i])==2000);
  for(unsigned k=0;k<2000;k++)assert(got[k]==(k>=500&&k<1500?0xa5:tail_value(i,130500+k)));
  assert(!fseek(f[i],BYTES-1000,SEEK_SET)&&fread(got,1,2000,f[i])==2000);
  for(unsigned k=0;k<2000;k++)assert(got[k]==(k<500?tail_value(i,BYTES-1000+k):k<1500?0xa5:0));
  assert(!fseek(f[i],BYTES+199000,SEEK_SET)&&fread(got,1,2000,f[i])==2000&&fread(got+1999,1,1,f[i])==0&&feof(f[i]));
  for(unsigned k=0;k<2000;k++)assert(got[k]==(k<1000?0:0xa5));
  assert(!tail_check(f[i],i,131000+1000,65536)&&!tail_check(f[i],i,0,131000));
 }
 /* Blocks of a reset or closed stream serve the next spill: rewriting every
    bank from the start does not make the spill file any longer. */
 long before=spill_bytes(folder);unsigned spilled=pool.spilled;assert(before>0&&spilled);
 for(unsigned i=0;i<STREAMS;i++)assert(!jgr_scratch_reset(&pool,f[i]));
 assert(!pool.spilled&&!pool.allocated&&!pool.blocks&&pool.file);
 for(size_t at=0;at<BYTES;at+=STEP)for(unsigned i=0;i<STREAMS;i++){
  size_t n=BYTES-at<STEP?BYTES-at:STEP;tail_fill(data,i+7,at,n);
  assert(fwrite(data,1,n,f[i])==n);
 }
 for(unsigned i=0;i<STREAMS;i++){assert(!fflush(f[i]));assert(!tail_check(f[i],i+7,0,65536)&&!tail_check(f[i],i+7,BYTES-65536,65536));}
 assert(spill_bytes(folder)<=before&&pool.opens==1&&maximum==1&&pool.peak<=pool.budget);
 unsigned spills=pool.spills;
 assert(!fclose(f[0]));assert(pool.file&&!access(spill_path(folder),F_OK));
 assert(!jgr_scratch_discard(&pool,f[1])&&!jgr_scratch_discard(&pool,f[2]));
 assert(!pool.streams&&!pool.allocated&&!pool.file&&!pool.path&&!pool.free_block&&!opened&&access(spill_path(folder),F_OK));
 printf("{\"spills\":%u,\"append_writes\":%u,\"block_bytes\":%zu}\n",spills,append_writes,append_largest);return 0;
}
/* A stream that spills while it holds little still appends through a tail,
   and one read back in order is fetched a block at a time, not page by page.
   Indexed reads keep their pages, and a rewrite is seen through both. */
static int ahead_test(const char *folder){
 enum {BYTES=600*1024,STEP=700,SMALL=40*1024};
 JgrScratchPool pool;jgr_scratch_init(&pool,65536);static unsigned char data[32768],got[1024];size_t bytes=0;
 FILE *pinned=stream(&pool,folder,0),*bank=stream(&pool,folder,1),*small=stream(&pool,folder,2);assert(pinned&&bank&&small);
 memset(data,9,sizeof data);assert(fwrite(data,1,sizeof data,pinned)==sizeof data&&jgr_scratch_view(&pool,pinned,&bytes));
 writes=0;largest_write=smallest_write=0;
 for(size_t at=0;at<BYTES;at+=STEP){
  size_t n=BYTES-at<STEP?BYTES-at:STEP;tail_fill(data,1,at,n);assert(fwrite(data,1,n,bank)==n);
 }
 assert(!fflush(bank)&&pool.spills==1&&pool.peak<=pool.budget);
 /* The bank could only reach 32 KiB beside the pinned stream, a quarter of
    which is no useful tail. It left in one write, and every append after
    it was a whole 16 KiB. */
 unsigned bank_writes=writes;
 assert(smallest_write==16384&&largest_write==32768&&bank_writes==1+(BYTES-32768)/16384);
 for(size_t at=0;at<SMALL;at+=STEP){
  size_t n=SMALL-at<STEP?SMALL-at:STEP;tail_fill(data,2,at,n);assert(fwrite(data,1,n,small)==n);
 }
 assert(!fflush(small)&&pool.spills==2&&smallest_write==16384&&pool.peak<=pool.budget);
 /* In order: two pages find the pattern, then one read per 64 KiB block. */
 reads=0;read_bytes=0;assert(!fseek(bank,0,SEEK_SET));
 for(size_t at=0;at<BYTES;at+=sizeof got){
  assert(fread(got,1,sizeof got,bank)==sizeof got);
  for(unsigned k=0;k<sizeof got;k++)assert(got[k]==tail_value(1,at+k));
 }
 unsigned ordered_reads=reads;size_t ordered_bytes=read_bytes;
 assert(ordered_reads<=2+BYTES/65536+1&&ordered_bytes<=BYTES);
 /* Two streams read in turn stay exact, whatever the buffer holds. */
 assert(!fseek(bank,0,SEEK_SET)&&!fseek(small,0,SEEK_SET));
 for(size_t at=0;at<SMALL;at+=sizeof got){
  assert(fread(got,1,sizeof got,bank)==sizeof got);
  for(unsigned k=0;k<sizeof got;k++)assert(got[k]==tail_value(1,at+k));
  assert(fread(got,1,sizeof got,small)==sizeof got);
  for(unsigned k=0;k<sizeof got;k++)assert(got[k]==tail_value(2,at+k));
 }
 /* A rewrite inside the block just read ahead is not hidden by it. */
 assert(!fseek(bank,200000,SEEK_SET));
 for(unsigned i=0;i<20;i++)assert(fread(got,1,sizeof got,bank)==sizeof got);
 memset(data,0x5a,300);
 assert(!fseek(bank,225000,SEEK_SET)&&fwrite(data,1,300,bank)==300&&!fflush(bank));
 assert(!fseek(bank,224900,SEEK_SET)&&fread(got,1,500,bank)==500);
 for(unsigned k=0;k<500;k++)assert(got[k]==(k>=100&&k<400?0x5a:tail_value(1,224900+k)));
 /* Indexed reads after it use pages again: far fewer bytes than blocks. */
 reads=0;read_bytes=0;
 for(unsigned i=0;i<40;i++){
  size_t at=(size_t)(i*7919u%140u)*4096u+100u;
  assert(!fseek(bank,(long)at,SEEK_SET)&&fread(got,1,24,bank)==24);
  for(unsigned k=0;k<24;k++)assert(got[k]==(at+k>=225000&&at+k<225300?0x5a:tail_value(1,at+k)));
 }
 assert(read_bytes<=40u*4096u);
 jgr_scratch_unview(&pool,pinned);
 assert(!fclose(pinned)&&!fclose(bank)&&!fclose(small));
 assert(!pool.streams&&!pool.allocated&&!pool.read_cache&&!pool.file&&!opened&&access(spill_path(folder),F_OK));
 printf("{\"bank_writes\":%u,\"ordered_reads\":%u,\"ordered_bytes\":%zu}\n",bank_writes,ordered_reads,ordered_bytes);return 0;
}
/* A converter that needs the heap in large pieces first takes back what the
   pool holds only to save card calls; when an allocation still fails, every
   stream that is not lent out leaves RAM as well. Nothing is lost either way. */
static int relieve_test(const char *folder){
 enum {BANK=1200*1024,MORE=300000,TABLE=10000,STEP=700};
 assert(!jgr_scratch_setup_phase(3));
 JgrScratchPool *p=jgr_scratch_begin();assert(p&&p->budget==1024*1024);
 static unsigned char data[70000];size_t bytes=0;
 FILE *pinned=stream(p,folder,0),*bank=stream(p,folder,1),*table=stream(p,folder,2);assert(pinned&&bank&&table);
 tail_fill(data,0,0,40000);assert(fwrite(data,1,40000,pinned)==40000);
 const unsigned char *view=jgr_scratch_view(p,pinned,&bytes);assert(view&&bytes==40000);
 for(size_t at=0;at<BANK;at+=STEP){size_t n=BANK-at<STEP?BANK-at:STEP;tail_fill(data,1,at,n);assert(fwrite(data,1,n,bank)==n);}
 for(size_t at=0;at<TABLE;at+=STEP){size_t n=TABLE-at<STEP?TABLE-at:STEP;tail_fill(data,2,at,n);assert(fwrite(data,1,n,table)==n);}
 assert(!fflush(bank)&&!fflush(table)&&p->spills==1&&p->spilled==1);
 /* A small read of the spilled bank brings the page cache in. */
 assert(!tail_check(bank,1,5000,100)&&p->read_cache);
 size_t held=p->allocated;assert(held==65536+65536+16384);
 writes=0;written_bytes=0;
 jgr_scratch_settle();
 /* The cache and the bank's tail are gone; the tail's bytes took one write. */
 assert(!p->read_cache&&p->allocated==held-65536&&writes==1&&written_bytes==BANK%65536);
 assert(!tail_check(bank,1,0,70000)&&!tail_check(bank,1,BANK-70000,70000));
 /* The next append takes a new tail. Its first write completes the block
    the old one left unfinished, and whole blocks follow. */
 writes=0;largest_write=smallest_write=0;written_bytes=0;
 assert(!fseek(bank,0,SEEK_END));
 for(size_t at=BANK;at<BANK+MORE;at+=STEP){size_t n=BANK+MORE-at<STEP?BANK+MORE-at:STEP;tail_fill(data,1,at,n);assert(fwrite(data,1,n,bank)==n);}
 assert(!fflush(bank)&&p->allocated==held);
 assert(smallest_write==65536-BANK%65536&&largest_write==65536&&writes==1+(MORE-(65536-BANK%65536))/65536);
 assert(!tail_check(bank,1,BANK-70000,70000)&&!tail_check(bank,1,BANK+MORE-70000,70000));
 /* Out of memory: all but the lent-out stream leave RAM, with their tails. */
 assert(jgr_scratch_relieve()==1&&jgr_scratch_relieve()==0);
 assert(!p->read_cache&&p->allocated==65536&&p->spilled==2);
 errno=EDOM;assert(!jgr_scratch_view(p,table,&bytes)&&!errno);
 for(unsigned k=0;k<40000;k++)assert(view[k]==tail_value(0,k));
 assert(!tail_check(table,2,0,TABLE)&&!tail_check(bank,1,0,4096)&&!tail_check(bank,1,BANK+MORE-70000,70000));
 /* Streams keep working afterwards, through tails of their own again. */
 assert(!fseek(table,0,SEEK_END));
 for(size_t at=TABLE;at<TABLE+30000;at+=STEP){size_t n=TABLE+30000-at<STEP?TABLE+30000-at:STEP;tail_fill(data,2,at,n);assert(fwrite(data,1,n,table)==n);}
 assert(!fflush(table)&&!tail_check(table,2,0,TABLE+30000)&&p->allocated>65536);
 jgr_scratch_unview(p,pinned);
 unsigned spills=p->spills;
 assert(!fclose(pinned)&&!fclose(bank)&&!jgr_scratch_discard(p,table)&&!jgr_scratch_end());
 assert(!p->streams&&!p->allocated&&!p->read_cache&&!p->file&&!opened&&access(spill_path(folder),F_OK));
 printf("{\"spills\":%u,\"released\":true}\n",spills);return 0;
}
/* Without a budget every stream writes through. Interleaved appends of
   several blocks each leave partial blocks behind other streams' blocks; the
   gaps are filled explicitly and every byte reads back. */
static int direct_test(const char *folder){
 enum {STREAMS=5,STEP=1000,BYTES=200*1000};
 JgrScratchPool pool;jgr_scratch_init(&pool,0);FILE *f[STREAMS];static unsigned char data[STEP];limit=1;
 for(unsigned i=0;i<STREAMS;i++){f[i]=stream(&pool,folder,i);assert(f[i]&&!setvbuf(f[i],NULL,_IONBF,0));}
 for(size_t at=0;at<BYTES;at+=STEP)for(unsigned i=0;i<STREAMS;i++){
  tail_fill(data,i,at,STEP);assert(fwrite(data,1,STEP,f[i])==STEP);
 }
 assert(pool.spills==STREAMS&&pool.spilled==STREAMS&&pool.opens==1&&maximum==1&&!pool.allocated&&!pool.peak);
 for(unsigned i=0;i<STREAMS;i++){assert(!tail_check(f[i],i,0,70000)&&!tail_check(f[i],i,BYTES-70000,70000));}
 /* Each stream holds four blocks; a closed stream's blocks are reused. */
 assert(pool.blocks==STREAMS*4u&&spill_bytes(folder)<=(long)(STREAMS*4u*65536u));
 assert(!fclose(f[0]));assert(pool.free_blocks==4);
 f[0]=stream(&pool,folder,0);assert(f[0]&&!setvbuf(f[0],NULL,_IONBF,0));
 for(size_t at=0;at<BYTES;at+=STEP){tail_fill(data,9,at,STEP);assert(fwrite(data,1,STEP,f[0])==STEP);}
 assert(pool.blocks==STREAMS*4u&&!pool.free_blocks&&!tail_check(f[0],9,0,70000)&&!tail_check(f[0],9,BYTES-70000,70000));
 for(unsigned i=1;i<STREAMS;i++)assert(!tail_check(f[i],i,65000,70000));
 for(unsigned i=0;i<STREAMS;i++)assert(!jgr_scratch_discard(&pool,f[i]));
 assert(!pool.streams&&!pool.file&&!opened&&access(spill_path(folder),F_OK));
 printf("{\"spills\":%u,\"open_max\":%u}\n",pool.spills,maximum);return 0;
}
int main(int argc,char **argv){
 if(argc==3 && !strcmp(argv[1],"large_spill"))return large_spill_test(argv[2]);
 if(argc==3 && !strcmp(argv[1],"tail"))return tail_test(argv[2]);
 if(argc==3 && !strcmp(argv[1],"direct"))return direct_test(argv[2]);
 if(argc==3 && !strcmp(argv[1],"ahead"))return ahead_test(argv[2]);
 if(argc==3 && !strcmp(argv[1],"relieve"))return relieve_test(argv[2]);
 if(argc==3){if(!strcmp(argv[1],"partial_write"))return partial_write_test(argv[2]);if(!strcmp(argv[1],"reclaim"))return reclaim_test(argv[2]);if(!strcmp(argv[1],"lazy"))return lazy_test(argv[2]);if(!strcmp(argv[1],"cache"))return cache_test(argv[2]);if(!strcmp(argv[1],"views"))return views_test(argv[2]);if(!strcmp(argv[1],"phase"))return phase_test(argv[2]);return 1;}
 if(argc!=4)return 2;unsigned budget=strtoul(argv[1],NULL,0);limit=strtoul(argv[2],NULL,0);
 JgrScratchPool pool;jgr_scratch_init(&pool,budget);FILE *streams[13]={0};char path[1024];unsigned char data[700],expected[45117],readback[45117];
 for(unsigned i=0;i<13;i++){snprintf(path,sizeof path,"%s/scratch-%02u.tmp",argv[3],i);streams[i]=jgr_scratch_open(&pool,path);if(!streams[i])return 3;}
 for(unsigned row=0;row<64;row++)for(unsigned i=0;i<13;i++){
  for(unsigned k=0;k<700;k++)data[k]=(unsigned char)(i*19+row*23+k*17);
  if(fwrite(data,1,700,streams[i])!=700)return 4;
 }
 for(unsigned i=0;i<13;i++){
  FILE *f=streams[i];if(fflush(f)||ftell(f)!=44800||fseek(f,1000,SEEK_SET)||fwrite("replacement",1,11,f)!=11||fseek(f,45100,SEEK_SET)||fwrite("ending after hole",1,17,f)!=17||fflush(f)||fseek(f,0,SEEK_END)||ftell(f)!=45117||fseek(f,-17,SEEK_END)||fread(data,1,17,f)!=17||memcmp(data,"ending after hole",17)||fseek(f,0,SEEK_SET)||fread(readback,1,sizeof readback,f)!=sizeof readback)return 5;
  for(unsigned row=0;row<64;row++)for(unsigned k=0;k<700;k++)expected[row*700+k]=(unsigned char)(i*19+row*23+k*17);
  memcpy(expected+1000,"replacement",11);memset(expected+44800,0,300);memcpy(expected+45100,"ending after hole",17);
  if(memcmp(readback,expected,sizeof expected)||fread(data,1,1,f)!=0||!feof(f))return 6;
  if(fseek(f,-1,SEEK_SET)==0)return 7;
  clearerr(f);
 }
 for(unsigned i=0;i<13;i++)if(fclose(streams[i]))return 8;
 if(pool.allocated||opened||pool.peak>budget||pool.read_cache||pool.first_stream||pool.streams)return 9;
 if(pool.file||pool.path||pool.free_block||pool.spilled||!access(spill_path(argv[3]),F_OK))return 10;
 printf("{\"budget\":%u,\"peak\":%zu,\"spills\":%u,\"open_max\":%u,\"open_calls\":%u}\n",budget,pool.peak,pool.spills,maximum,pool.opens);return 0;
}
'''


class Scratch(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='jgr-scratch-test-')
        cls.root = Path(cls.temp.name)
        (cls.root/'driver.c').write_text(DRIVER)
        cls.driver = cls.root/'driver'
        subprocess.run(['cc', '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                        '-I', str(ROOT/'psp/src'), str(cls.root/'driver.c'),
                        str(ROOT/'psp/src/portable_scratch.c'), '-o', str(cls.driver)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def exercise(self, budget, limit=1):
        folder = self.root/f"{budget}-{limit}"
        folder.mkdir()
        run = subprocess.run([self.driver, str(budget), str(limit), folder], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        report = json.loads(run.stdout)
        self.assertLessEqual(report['open_max'], 1)
        self.assertLessEqual(report['peak'], budget)
        return report

    def test_optional_residency_reclaimed_before_spill_with_nested_lifetime(self):
        report = self.mode('reclaim')
        self.assertTrue(report['callback_before_spill'])
        self.assertTrue(report['nested_scope_restored'])

    def test_partial_backing_writes_keep_source_and_cleanup_unpublished_files(self):
        report = self.mode('partial_write')
        self.assertTrue(report['failed_spill_keeps_ram'])
        self.assertTrue(report['partial_backing_removed'])

    def test_large_spill_writes_bounded_blocks_and_retries_only_unwritten_bytes(self):
        report = self.mode('large_spill')
        self.assertEqual(report['bounded_bytes'],65536)
        self.assertTrue(report['partial_suffix_recovered'])
        self.assertTrue(report['zero_stopped'])

    def test_memory_only_streams_need_no_disk_handles(self):
        result = self.exercise(1024*1024)
        self.assertEqual((result['spills'], result['open_max']), (0, 0))

    def test_mixed_streams_stay_within_shared_memory_budget(self):
        result = self.exercise(32768)
        self.assertGreater(result['spills'], 0)

    def test_all_thirteen_spilled_streams_share_one_descriptor(self):
        # PSP firmware refuses further opens once a device holds its quota of
        # descriptors. Thirteen spill files used to need thirteen of them.
        result = self.exercise(0)
        self.assertEqual((result['spills'], result['open_max'], result['open_calls']), (13, 1, 1))

    def test_spilled_banks_append_whole_blocks_and_reuse_released_ones(self):
        report = self.mode('tail')
        self.assertEqual(report['block_bytes'], 65536)
        self.assertGreaterEqual(report['spills'], 1)

    def test_small_spills_append_through_a_tail_and_ordered_reads_take_whole_blocks(self):
        report = self.mode('ahead')
        self.assertEqual(report['bank_writes'], 1+(600*1024-32768)//16384)
        # Two pages before the pattern shows, then one read per block.
        self.assertLessEqual(report['ordered_reads'], 12)
        self.assertLessEqual(report['ordered_bytes'], 600*1024)

    def test_settling_returns_tails_and_relief_moves_unlent_streams_out_of_ram(self):
        self.assertEqual(self.mode('relieve'), {'spills': 2, 'released': True})

    def test_unbudgeted_streams_interleave_blocks_without_holes(self):
        # Five streams, plus the one reopened over a closed stream's blocks.
        self.assertEqual(self.mode('direct'), {'spills': 6, 'open_max': 1})

    def test_lazy_validation_only_owned_cleanup_and_failure_lifetime(self):
        report=self.mode('lazy')
        self.assertEqual(report['ram_path_operations'],0)
        self.assertEqual(report['rejected_types'],3)
        self.assertTrue(report['close_and_remove_errors_preserved'])

    def mode(self, name):
        folder = self.root/name
        folder.mkdir()
        run = subprocess.run([self.driver, name, folder], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, f'{name}: exit{run.returncode} {run.stderr}')
        return json.loads(run.stdout)

    def test_cached_indexed_reads_rewrites_reopens_errors_and_reset(self):
        result = self.mode('cache')
        self.assertLessEqual(result['reads'], 16)
        self.assertLessEqual(result['read_bytes'], 65536)
        self.assertLessEqual(result['open_max'], 1)

    def test_borrowed_view_pins_bank_and_largest_spill_protects_small_tables(self):
        result = self.mode('views')
        self.assertEqual(result['spills'], 2)
        self.assertLessEqual(result['peak'], 32768)

    def test_phase_policy_rejects_live_scopes_and_returns_small_replay_budget(self):
        self.assertEqual(self.mode('phase')['normal_budget'], 18*1024*1024)


if __name__ == '__main__':
    unittest.main()
