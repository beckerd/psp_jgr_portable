"""Payload-free PVR addressing parity, including malformed and truncated inputs."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DRIVER = r'''
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fail_alloc;
static void *decoder_malloc(size_t n){return fail_alloc?NULL:malloc(n);}
#define malloc decoder_malloc
#include "portable_convert.c"
#undef malloc
/* No filesystem/disc input is needed by this synthetic decoder test. */
int jgr_disc_read(JgrDisc *d,const JgrDiscFile *f,uint32_t off,void *out,size_t n)
{(void)d;(void)f;(void)off;(void)out;(void)n;return -1;}
static unsigned reference_twiddle(unsigned x,unsigned y)
{unsigned n=0;for(unsigned i=0;i<10;i++){n|=((y>>i)&1)<<(2*i);n|=((x>>i)&1)<<(2*i+1);}return n;}
static unsigned reference_mip(unsigned width,int vq)
{unsigned n=0;for(unsigned s=1;s<width;s*=2){unsigned b=vq?s*s/4:s*s*2;n+=b?b:1;}return n;}
static unsigned entries_for(unsigned df,unsigned w)
{return (df==3||df==4)?256:df==0x10?(w<=16?16:w<=32?32:w<=64?128:256):(w<=16?16:w<=32?64:256);}
static unsigned offset_for(const unsigned char *b,unsigned size,unsigned df,unsigned w,unsigned h,unsigned x,unsigned y)
{
 unsigned at=0;
 if(df==1||df==2||df==0x12)at=(df==1?0:reference_mip(w,0)+2)+2*reference_twiddle(x,y);
 else if(df==3||df==4||df==0x10||df==0x11){
  unsigned entries=entries_for(df,w);
  unsigned index=entries*8+((df==4||df==0x11)?reference_mip(w,1):0)+reference_twiddle(x/2,y/2);
  if(index>=size||b[index]>=entries)return UINT32_MAX;
  at=8*b[index]+2*((x&1)*2+(y&1));
 }else if(df==9||df==0xb)at=2*(y*w+x);
 else if(df==0xd){unsigned s=w<h?w:h;at=2*((y/s*(w/s)+x/s)*s*s+reference_twiddle(x%s,y%s));}
 else return UINT32_MAX;
 return at>=size||size-at<2?UINT32_MAX:at;
}
static int compare(const unsigned char *b,unsigned size,unsigned pf,unsigned df,unsigned w,unsigned h)
{
 unsigned char *actual=jgr_pvr_decode_payload(b,size,pf,df,w,h);int valid=1;
 for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
  unsigned at=offset_for(b,size,df,w,h,x,y);
  if(at==UINT32_MAX){valid=0;goto done;}
 }
 assert(actual);
 for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
  unsigned at=offset_for(b,size,df,w,h,x,y);
  assert(actual);unsigned v=b[at]|((unsigned)b[at+1]<<8),r,g,blue,a;
  if(pf==0){r=(v>>10&31)*255/31;g=(v>>5&31)*255/31;blue=(v&31)*255/31;a=(v&32768)?255:0;}
  else if(pf==1){r=(v>>11&31)*255/31;g=(v>>5&63)*255/63;blue=(v&31)*255/31;a=255;}
  else{r=(v>>8&15)*17;g=(v>>4&15)*17;blue=(v&15)*17;a=(v>>12&15)*17;}
  unsigned char *p=actual+4*(y*w+x);assert(p[0]==r&&p[1]==g&&p[2]==blue&&p[3]==a);
 }
 done:assert((actual!=NULL)==valid);free(actual);return valid;
}
/* A VQ picture with its own levels, as jgr_pvr_model_mips reads it: 256
   codebook entries of four 565 texels, then the index images from 1x1 up. */
static unsigned chain_source(unsigned char *b,unsigned width,int few)
{
 for(unsigned i=0;i<1024;i++){unsigned v=few?((i>>2)&63)<<5:(i*61u+7u)&0xffffu;b[2*i]=(unsigned char)v;b[2*i+1]=(unsigned char)(v>>8);}
 unsigned n=2048+reference_mip(width,1)+width*width/4;
 for(unsigned i=2048;i<n;i++)b[i]=(unsigned char)(i*37u+(i>>5));
 return n;
}
static unsigned chain_texel(const unsigned char *b,unsigned w,unsigned x,unsigned y)
{
 unsigned entry=b[2048+reference_mip(w,1)+reference_twiddle(x/2,y/2)],at=entry*8+2*(w==1?3:(x&1)*2+(y&1));
 unsigned v=b[at]|((unsigned)b[at+1]<<8);
 return (v&0x07e0u)|((v&31u)<<11)|(v>>11); /* stored with red in the low bits */
}
static uint16_t reducer_seen[8192];static unsigned reducer_count,reducer_calls;static int reducer_mode;
static int test_reducer(unsigned pf,const uint16_t *colors,unsigned count,uint16_t palette[256],unsigned *palette_count,unsigned char *indices)
{
 reducer_calls++;assert(pf==1&&count&&count<=8192);
 if(reducer_mode==1)return 1;                       /* declines */
 if(reducer_mode==2){errno=ENOMEM;return -1;}       /* fails */
 memcpy(reducer_seen,colors,count*sizeof *colors);reducer_count=count;
 for(unsigned i=0;i<64;i++)palette[i]=(uint16_t)(i<<5); /* one entry per green value */
 for(unsigned i=0;i<count;i++)indices[i]=(unsigned char)((colors[i]>>5)&63);
 *palette_count=reducer_mode==3?257:reducer_mode==4?0:64;
 if(reducer_mode==5)indices[count-1]=64;            /* an index outside its palette */
 return 0;
}
static unsigned char *chain_output(FILE *f,unsigned *bytes)
{
 long end=ftell(f);assert(end>=0&&!fseek(f,0,SEEK_SET));
 unsigned char *out=malloc((size_t)end+1);assert(out&&fread(out,1,(size_t)end,f)==(size_t)end);
 assert(!fseek(f,0,SEEK_SET));*bytes=(unsigned)end;return out;
}
static unsigned mip_chains(void)
{
 unsigned char *raw=malloc(4096);assert(raw);unsigned checked=0;
 for(unsigned base=64;base>=32;base/=2){
  unsigned size=chain_source(raw,64,0),layout=0,alpha=1,palette_bytes=0,bytes=0,levels=model_mip_levels(base);
  FILE *f=tmpfile();assert(f);
  reducer_mode=0;reducer_calls=0;
  assert(!jgr_pvr_model_mips_reduced(raw,size,1,4,64,base,test_reducer,f,&layout,&alpha,&palette_bytes));
  assert(reducer_calls==1&&layout==((2u<<4)|levels|MODEL_MIP_INDEXED)&&!alpha&&palette_bytes==128);
  unsigned char *out=chain_output(f,&bytes);
  assert(bytes==128+model_mip_chain_bytes(base,base,layout));
  for(unsigned i=0;i<64;i++)assert((out[2*i]|((unsigned)out[2*i+1]<<8))==i<<5);
  /* The reducer saw every level from the base, row after row, and its
     indices are where the swizzled 16x8 tiles put each texel. */
  unsigned seen=0,image=128;
  for(unsigned level=0;level<=levels;level++){
   unsigned w=base>>level,stride=w<16?16:w,rows=w<8?8:w;
   for(unsigned y=0;y<w;y++)for(unsigned x=0;x<w;x++){
    unsigned value=chain_texel(raw,w,x,y);
    assert(reducer_seen[seen]==value);seen++;
    assert(out[image+((y/8)*(stride/16)+x/16)*128+(y%8)*16+x%16]==((value>>5)&63));checked++;
   }
   image+=stride*rows;
  }
  assert(seen==reducer_count&&image==bytes);free(out);
  /* Declined: the chain in direct colours, as without a reducer. */
  unsigned plain_layout=0,plain_bytes=0,other=0;
  assert(!jgr_pvr_model_mips(raw,size,1,4,64,base,0,f,&plain_layout,&alpha,&palette_bytes));
  unsigned char *plain=chain_output(f,&plain_bytes);
  assert(plain_layout==((2u<<4)|levels)&&!palette_bytes&&plain_bytes==model_mip_chain_bytes(base,base,plain_layout));
  reducer_mode=1;
  assert(!jgr_pvr_model_mips_reduced(raw,size,1,4,64,base,test_reducer,f,&layout,&alpha,&palette_bytes));
  out=chain_output(f,&other);
  assert(layout==plain_layout&&!palette_bytes&&other==plain_bytes&&!memcmp(out,plain,plain_bytes));free(out);free(plain);
  /* Failed, or a palette the chain cannot use: no chain, never another one. */
  for(reducer_mode=2;reducer_mode<=5;reducer_mode++){
   errno=0;assert(jgr_pvr_model_mips_reduced(raw,size,1,4,64,base,test_reducer,f,&layout,&alpha,&palette_bytes)==-1);
   assert(errno==(reducer_mode==2?ENOMEM:EINVAL));
  }
  reducer_mode=0;fail_alloc=1;errno=0;
  assert(jgr_pvr_model_mips_reduced(raw,size,1,4,64,base,test_reducer,f,&layout,&alpha,&palette_bytes)==-1&&errno==ENOMEM);
  fail_alloc=0;
  /* 64 colours fit one palette: the reducer is not asked, and the bytes
     are those of the exact indexed chain. */
  size=chain_source(raw,64,1);reducer_calls=0;
  assert(!fseek(f,0,SEEK_SET)&&!jgr_pvr_model_mips(raw,size,1,4,64,base,1,f,&plain_layout,&alpha,&palette_bytes));
  plain=chain_output(f,&plain_bytes);
  assert(plain_layout==((2u<<4)|levels|MODEL_MIP_INDEXED)&&palette_bytes==128);
  assert(!jgr_pvr_model_mips_reduced(raw,size,1,4,64,base,test_reducer,f,&layout,&alpha,&palette_bytes));
  out=chain_output(f,&other);
  assert(!reducer_calls&&layout==plain_layout&&other==plain_bytes&&!memcmp(out,plain,plain_bytes));free(out);free(plain);
  fclose(f);
 }
 free(raw);return checked;
}
static unsigned required_bytes(unsigned df,unsigned w,unsigned h)
{
 if(df==1||df==2||df==0x12)return (df==1?0:reference_mip(w,0)+2)+2*reference_twiddle(w-1,h-1)+2;
 if(df==3||df==4||df==0x10||df==0x11)return entries_for(df,w)*8+((df==4||df==0x11)?reference_mip(w,1):0)+reference_twiddle((w-1)/2,(h-1)/2)+1;
 return 2*w*h;
}
int main(void)
{
 for(unsigned y=0;y<1024;y++)for(unsigned x=0;x<1024;x++)assert(twiddle(x,y)==reference_twiddle(x,y));
 assert(twiddle(UINT32_MAX,UINT32_MAX)==reference_twiddle(UINT32_MAX,UINT32_MAX));
 const unsigned formats[]={1,2,0x12,3,4,0x10,0x11,9,0xb,0xd};
 const unsigned bytes=3*1024*1024;unsigned char *payload=malloc(bytes);assert(payload);
 unsigned cases=0;
 for(unsigned k=0;k<sizeof formats/sizeof *formats;k++)for(unsigned w=1;w<=1024;w*=2){
  unsigned df=formats[k],entries=entries_for(df,w);int vq=df==3||df==4||df==0x10||df==0x11;
  for(unsigned i=0;i<bytes;i++){unsigned v=(i*37u+(i>>3)*17u+(i>>11))&255;payload[i]=(unsigned char)(vq&&i>=entries*8?v%entries:v);}
  for(unsigned h=1;h<=1024;h*=2)for(unsigned pf=0;pf<3;pf++){assert(compare(payload,bytes,pf,df,w,h));cases++;}
  /* Truncation, missing texel byte, or missing VQ codebook/index must fail. */
  assert(!jgr_pvr_decode_payload(payload,0,0,df,w,w));
  assert(!jgr_pvr_decode_payload(payload,1,0,df,w,w));
  if(vq&&entries<256){unsigned index=entries*8+((df==4||df==0x11)?reference_mip(w,1):0);unsigned char keep=payload[index];payload[index]=(unsigned char)entries;assert(!jgr_pvr_decode_payload(payload,bytes,0,df,w,w));payload[index]=keep;}
 }
 /* Exact last-byte bounds for tall/wide/single-pixel images. An unused Morton
    gap must not become a new rejection when validating whole blocks. */
 const unsigned dimensions[][2]={{1,1},{1,16},{16,1},{2,2},{4,32},{32,4},{16,16},{64,32},{32,64},{256,8},{8,256}};
 unsigned edge_cases=0;
 for(unsigned k=0;k<10;k++)for(unsigned d=0;d<sizeof dimensions/sizeof *dimensions;d++){
  unsigned df=formats[k],w=dimensions[d][0],h=dimensions[d][1],need=required_bytes(df,w,h),entries=entries_for(df,w);
  int vq=df==3||df==4||df==0x10||df==0x11;
  for(unsigned i=0;i<need;i++)payload[i]=(unsigned char)(vq&&i>=entries*8?i%entries:(i*1777u+(i>>2)));
  for(unsigned pf=0;pf<3;pf++){
   assert(compare(payload,need,pf,df,w,h));assert(!compare(payload,need-1,pf,df,w,h));edge_cases+=2;
  }
  if(w*h<=4)for(unsigned n=0;n<need;n++){assert(!compare(payload,n,0,df,w,h));edge_cases++;}
 }
 for(unsigned variant=0;variant<2;variant++){
  unsigned w=variant?8:1,h=variant?1:8,base=16*8,need=required_bytes(0x10,w,h);
  memset(payload,0,need);payload[base+(variant?1:2)]=16;
  assert(compare(payload,need,0,0x10,w,h));edge_cases++;
  payload[base+reference_twiddle((w-1)/2,(h-1)/2)]=16;
  assert(!compare(payload,need,0,0x10,w,h));edge_cases++;
 }
 fail_alloc=1;assert(!jgr_pvr_decode_payload(payload,bytes,0,1,16,16));fail_alloc=0;
 assert(!jgr_pvr_decode_payload(NULL,bytes,0,1,16,16));
 assert(!jgr_pvr_decode_payload(payload,bytes,3,1,16,16));
 assert(!jgr_pvr_decode_payload(payload,bytes,0,0,16,16));
 assert(!jgr_pvr_decode_payload(payload,bytes,0,1,0,16));
 assert(!jgr_pvr_decode_payload(payload,bytes,0,1,16,3));
 assert(!jgr_pvr_decode_payload(payload,bytes,0,1,2048,16));
 free(payload);printf("formats=10 sizes=121 colors=3 cases=%u twiddle_coordinates=1048576 edge_cases=%u\n",cases,edge_cases);
 printf("reduced_chain_texels=%u\n",mip_chains());return 0;
}
'''


class PvrDecode(unittest.TestCase):
    def test_reference_all_layouts_sizes_colors_and_bounds(self):
        if not shutil.which('cc'):
            self.skipTest('Host compiler unavailable')
        with tempfile.TemporaryDirectory(prefix='jgr-pvr-decode-') as tmp:
            work = Path(tmp)
            (work/'driver.c').write_text(DRIVER)
            exe = work/'decode'
            subprocess.run(['cc', '-std=c99', '-O2', '-ffp-contract=off',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-Wall', '-Wextra', '-Werror', '-I'+str(ROOT/'psp/src'),
                            str(work/'driver.c'), '-lm', '-o', str(exe)], check=True)
            result = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('cases=3630 twiddle_coordinates=1048576', result.stdout)
            # bases 64 and 32 of one picture: 5,461 and 1,365 texels
            self.assertIn('reduced_chain_texels=6826', result.stdout)

    def test_psp_compile(self):
        cc = os.environ.get('PSP_CC')
        if not cc:
            self.skipTest('Set PSP_CC')
        with tempfile.TemporaryDirectory(prefix='jgr-pvr-psp-') as tmp:
            subprocess.run([cc, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-I'+str(ROOT/'psp/src'), '-c', str(ROOT/'psp/src/portable_convert.c'),
                            '-o', str(Path(tmp)/'convert.o')], check=True)


if __name__ == '__main__':
    unittest.main()
