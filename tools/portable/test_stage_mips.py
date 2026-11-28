"""Exact authored-mip selection with optional session source fingerprints.

Synthetic tests need no game data. Supported-disc integration is opt-in and
compares against the existing asset catalog, including missing-cache fallback.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
SOURCES=['portable_stage','portable_stage_pack','portable_scratch','portable_models','portable_disc','portable_indexed','portable_convert','portable_stage_derived']
HARNESS=r'''
#include "portable_stage_derived.h"
#include "portable_indexed.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
static void failed_capture(JgrDisc *disc,const JgrStageTextureSource *source,const unsigned char *rgba,FILE *stream,void *user){
 (void)disc;(void)source;(void)rgba;(void)user;
 /* An optional failed reader can leave EOF; the stage owner restores its
  * append cursor and clean stream state before the next texture write. */
 fseek(stream,0,SEEK_END);while(fgetc(stream)!=EOF){}
}
int main(int argc,char **argv){
 if(argc!=6)return 2;
 JgrDisc *disc=NULL,*other=NULL;char error[192];unsigned stage=(unsigned)strtoul(argv[3],NULL,10);
 if(jgr_disc_open(&disc,argv[1],error,sizeof error)){fprintf(stderr,"%s\n",error);return 3;}
 int capture=!strcmp(argv[5],"failed-observer")||!strcmp(argv[5],"capture")||!strcmp(argv[5],"reset")||!strcmp(argv[5],"other-disc")||!strcmp(argv[5],"partial")||!strcmp(argv[5],"no-identity");
 if(!strcmp(argv[5],"fallback"))jgr_stage_mips_test_limits(2048,0);
 if(!strcmp(argv[5],"partial"))jgr_stage_mips_test_limits(1,8192);
 if(!strcmp(argv[5],"no-identity"))jgr_stage_mips_test_limits(0,8192);
 if(capture){
  jgr_stage_mips_cache_begin(disc);jgr_stage_texture_capture(disc,!strcmp(argv[5],"failed-observer")?failed_capture:jgr_stage_mips_capture,NULL);
  FILE *city=tmpfile(),*owners=tmpfile();if(!city||!owners)return 4;
  if(jgr_stage_city_geometry(disc,stage,argv[4],city,owners))return 5;
  if(fclose(city)||fclose(owners))return 6;
  jgr_stage_texture_capture(NULL,NULL,NULL);
  if(!strcmp(argv[5],"reset"))jgr_stage_mips_cache_begin(disc);
  if(!strcmp(argv[5],"other-disc")&&jgr_disc_open(&other,argv[1],error,sizeof error))return 7;
 }
 FILE *jgs=fopen(argv[2],"rb");if(!jgs)return 8;
 JgrStageMipsStats captured;jgr_stage_mips_stats(&captured);jgr_stage_mips_stats_reset();
 clock_t start=clock();int result=jgr_stage_mips(other?other:disc,jgs,stage,stdout);clock_t finish=clock();
 JgrStageMipsStats stats;jgr_stage_mips_stats(&stats);
 fprintf(stderr,"{\"status\":%d,\"cpu_seconds\":%.9f,\"captured_before\":%u,\"sources\":%u,\"identity_hits\":%u,\"base_encodes\":%u,\"aliases\":%u,\"lower_candidates\":%u,\"eager_fallbacks\":%u}\n",result,(double)(finish-start)/CLOCKS_PER_SEC,captured.captured,stats.sources,stats.identity_hits,stats.base_encodes,stats.aliases,stats.lower_candidates,stats.eager_fallbacks);
 fclose(jgs);jgr_stage_mips_cache_end();jgr_disc_close(other);jgr_disc_close(disc);return result?9:fflush(stdout)!=0;
}
'''
UNIT=r'''
#include <assert.h>
#include <stdlib.h>
static size_t fail_malloc_size,fail_realloc_size;
static void *test_malloc(size_t n){return n==fail_malloc_size?NULL:malloc(n);}
static void *test_realloc(void *p,size_t n){return n==fail_realloc_size?NULL:realloc(p,n);}
#define malloc test_malloc
#define realloc test_realloc
#include "portable_stage_derived.c"
#undef malloc
#undef realloc
static unsigned old_twiddle(unsigned x,unsigned y){unsigned n=0;for(unsigned bit=0;bit<10;bit++){n|=((y>>bit)&1)<<(2*bit);n|=((x>>bit)&1)<<(2*bit+1);}return n;}
static void source_image(unsigned char *raw,unsigned size,unsigned value){for(unsigned i=0;i+1<size;i+=2){raw[i]=value;raw[i+1]=value>>8;}}
int main(void){
 for(unsigned y=0;y<1024;y++)for(unsigned x=0;x<1024;x++)assert(mip_twiddle(x,y)==old_twiddle(x,y));
 /* Stage capture uses the shared PVR decoder. Prove its complete base image
  * equals mip_decode for every captured layout and pixel format. */
 const unsigned formats[]={2,4,0x11,0x12};
 for(unsigned width=64;width<=256;width*=2)for(unsigned format=0;format<4;format++)for(unsigned pf=0;pf<3;pf++) {
  unsigned bytes=3*width*width+4096;unsigned char *payload=malloc(bytes);assert(payload);
  for(unsigned i=0;i<bytes;i++)payload[i]=(unsigned char)(i*73+(i>>7));
  unsigned char *shared=jgr_pvr_decode_payload(payload,bytes,pf,formats[format],width,width);
  unsigned char *authored=mip_decode(payload,bytes,pf,formats[format],width,width);
  assert(shared&&authored&&!memcmp(shared,authored,width*width*4));free(shared);free(authored);free(payload);
 }
 /* Independent lower levels with one solid source color and exact opaque
  * palette. Same base aliases may still disagree, or have transparent lower
  * levels; transparent aliases do not establish or conflict with a match. */
 unsigned char raw[10924],palette[1024]={0};MipSource source={1,2,64,sizeof raw,0};
 source_image(raw,sizeof raw,0xf800);palette[0]=255;palette[3]=255;palette[4+1]=255;palette[4+3]=255;
 MipTexture t={0};t.width=t.height=64;t.cost=1280;
 assert(!mip_lower(raw,&source,palette,&t));assert(t.matched&&t.quality&&!t.ambiguous);
 assert(!mip_lower(raw,&source,palette,&t));assert(!t.ambiguous);
 source_image(raw,sizeof raw,0x07e0);assert(!mip_lower(raw,&source,palette,&t));assert(t.ambiguous);free(t.lower);
 memset(&t,0,sizeof t);t.width=t.height=64;t.cost=1280;source.pf=0;source_image(raw,sizeof raw,0x7c00);
 assert(!mip_lower(raw,&source,palette,&t));assert(!t.matched&&!t.lower);
 source_image(raw,sizeof raw,0xfc00);assert(!mip_lower(raw,&source,palette,&t));assert(t.matched&&t.quality);
 source_image(raw,sizeof raw,0x7c00);assert(!mip_lower(raw,&source,palette,&t));assert(!t.ambiguous);free(t.lower);
 /* Quality belongs to the first opaque alias, even when later aliases encode
  * identically but have a different squared error against the palette. */
 memset(&t,0,sizeof t);t.width=t.height=64;t.cost=1280;source.pf=1;memset(palette,0,sizeof palette);palette[3]=255;
 source_image(raw,sizeof raw,0xffff);assert(!mip_lower(raw,&source,palette,&t));assert(t.matched&&!t.quality);
 source_image(raw,sizeof raw,0);assert(!mip_lower(raw,&source,palette,&t));assert(!t.ambiguous&&!t.quality);free(t.lower);
 /* Repeated colours must contribute their error once per pixel, including at
  * the quality cutoff. Equally close entries keep the first opaque index. */
 unsigned char repeated[16*16*4],indexed[16*16],tied[1024]={0};
 tied[2*4+3]=tied[9*4+3]=255;
 for(unsigned shade=12;shade<=13;shade++){
  memset(repeated,shade,sizeof repeated);
  for(unsigned i=0;i<16*16;i++)repeated[4*i+3]=255;
  int good=-1;assert(!mip_quantize(repeated,16,tied,indexed,&good));assert(good==(shade==12));
  for(unsigned i=0;i<sizeof indexed;i++)assert(indexed[i]==2);
 }
 /* The one-pixel VQ level selects the bottom-right texel, distinct from all
  * three other corners. The following 2x2 level has its own index. */
 unsigned char vq[2050]={0};vq[2048]=1;vq[2049]=2;
 vq[14]=0x00;vq[15]=0xf8;vq[16]=0x1f;
 unsigned char *one=mip_decode(vq,sizeof vq,1,4,128,1),*two=mip_decode(vq,sizeof vq,1,4,128,2);
 assert(one&&two&&one[0]==255&&one[2]==0&&two[0]==0&&two[2]==255);free(one);free(two);
 assert(!mip_decode(vq,2048,1,4,128,1));
 /* Every lower image occupies whole swizzle tiles, even at 1x1. */
 unsigned char fullbase[2048]={0};fullbase[3]=255;
 memset(&t,0,sizeof t);t.width=t.height=32;t.full=1;source.pf=2;source_image(raw,sizeof raw,0x8f00);
 assert(mip_full_levels(256)==7&&mip_full_levels(128)==7&&mip_full_levels(64)==6);
 assert(!mip_lower(raw,&source,fullbase,&t));assert(t.matched&&t.quality&&t.layout.levels==5&&!t.layout.packed4);
 assert(t.layout.palette_bytes==32&&t.cost==32+1024+256+4*128);
 for(unsigned i=0;i<1024;i++)assert(!memcmp(t.lower+t.lower[32+i]*4,fullbase,4));
 unsigned end=32+1024+256;
 for(unsigned w=8;w;w/=2,end+=128)for(unsigned y=0;y<8;y++)for(unsigned x=0;x<16;x++) {
  unsigned index=t.lower[end+y*16+x];
  if(x<w && y<w)assert(t.lower[4*index]==255&&t.lower[4*index+3]==136);else assert(!index);
 }
 assert(!mip_lower(raw,&source,fullbase,&t)&&!t.ambiguous);
 raw[2]=0x0f; /* Only the 1x1 image differs between these two aliases. */
 assert(!mip_lower(raw,&source,fullbase,&t)&&t.ambiguous);free(t.lower);
 raw[2]=0;
 for(unsigned i=0;i<256;i++){fullbase[i*4]=(unsigned char)i;fullbase[i*4+3]=255;}
 for(unsigned i=0;i<1024;i++)fullbase[1024+i]=(unsigned char)i;
 memset(&t,0,sizeof t);t.width=t.height=32;t.full=1;
 assert(!mip_lower(raw,&source,fullbase,&t));assert(t.layout.packed4==2&&!t.layout.palette_bytes&&t.cost==(1024+256+64)*4+3*128);
 for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++) {
  unsigned index=fullbase[1024+mip_full_at(x,y,32,1)];assert(!memcmp(t.lower+mip_full_at(x,y,32,4),fullbase+index*4,4));
 }
 for(unsigned i=1024*4;i<(1024+256+64)*4;i+=4)assert(t.lower[i]==255&&t.lower[i+3]==136);
 end=(1024+256+64)*4;
 for(unsigned w=4;w;w/=2,end+=128)for(unsigned y=0;y<8;y++)for(unsigned x=0;x<4;x++){
  unsigned i=end+(y*4+x)*4;
  if(x<w && y<w)assert(t.lower[i]==255&&t.lower[i+3]==136);else assert(!der_word(t.lower+i));
 }
 free(t.lower);
 /* The 1x1 authored level has a different alpha. Promoting this chain to
  * RGBA preserves the pre-existing 16x16/8x8 palette approximation. */
 source_image(raw,sizeof raw,0xf001);raw[2]=0x0f;raw[3]=0;
 memset(&t,0,sizeof t);t.width=t.height=32;t.full=1;source.pf=2;
 assert(!mip_lower(raw,&source,fullbase,&t)&&t.layout.packed4==2);
 assert(der_word(t.lower+1024*4)==0xff000000u);
 assert(der_word(t.lower+t.cost-128)==0x00ff0000u);
 free(t.lower);
 /* DMA-aligned twiddled data stores its authored 1x1 at offset six. */
 source.df=0x12;raw[6]=0xf0;raw[7]=0x0f;
 memset(&t,0,sizeof t);t.width=t.height=32;t.full=1;
 assert(!mip_lower(raw,&source,fullbase,&t)&&t.layout.packed4==2);
 assert(der_word(t.lower+t.cost-128)==0x0000ffffu);free(t.lower);
 /* Generated far images preserve their full base and filter independently
  * of original PVR matching. A checkerboard has an exact gray-128 chain. */
 unsigned char generated[2048];
 for(unsigned i=0;i<256;i++){generated[4*i]=generated[4*i+1]=generated[4*i+2]=(unsigned char)i;generated[4*i+3]=255;}
 for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++)generated[1024+mip_full_at(x,y,32,1)]=((x+y)&1)?255:0;
 FILE *gf=tmpfile();assert(gf&&fwrite(generated,1,sizeof generated,gf)==sizeof generated);
 assert(!fseek(gf,0,SEEK_SET));
 Derived gd={0};gd.file=gf;gd.size=sizeof generated;
 memset(&t,0,sizeof t);t.width=t.height=32;t.pixels=1024;t.full=1;
 assert(!mip_generated_lower(&gd,&t));assert(t.layout.levels==2&&t.cost==2432);
 assert(!memcmp(t.lower,generated,sizeof generated));
 for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++)assert(t.lower[2048+mip_full_at(x,y,16,1)]==128);
 for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)assert(t.lower[2304+mip_full_at(x,y,16,1)]==128);
 free(t.lower);fclose(gf);
 JgrDisc *disc=(JgrDisc *)(uintptr_t)1,*other=(JgrDisc *)(uintptr_t)2;
 JgrStageTextureSource capture={{4096,20000},16,64,64,64,64,0,1024};
 unsigned char image[64*64*4];memset(image,255,sizeof image);FILE *encoded=tmpfile();assert(encoded);
 unsigned char data[5120];memset(data,37,sizeof data);assert(fwrite(data,1,sizeof data,encoded)==sizeof data);
 jgr_stage_mips_cache_begin(disc);fail_malloc_size=sizeof(MipIdentities);
 jgr_stage_mips_capture(disc,&capture,image,encoded,NULL);assert(!mip_cache.count&&!mip_cache.slabs);fail_malloc_size=0;
 jgr_stage_mips_capture(disc,&capture,image,encoded,NULL);
 MipIdentity *identity=mip_identity(disc,&capture.file,capture.gbix,64);assert(identity&&identity->opaque);
 JgrSha256 hash;unsigned char digest[32];jgr_sha256_init(&hash);jgr_sha256_update(&hash,data,sizeof data);jgr_sha256_final(&hash,digest);assert(!memcmp(identity->sha,digest,32));
 assert(!mip_identity(other,&capture.file,capture.gbix,64));assert(!mip_identity(disc,&capture.file,capture.gbix,128));
 JgrDiscFile changed=capture.file;changed.size++;assert(!mip_identity(disc,&changed,capture.gbix,64));changed=capture.file;changed.offset++;assert(!mip_identity(disc,&changed,capture.gbix,64));
 assert(!mip_identity(disc,&capture.file,capture.gbix+4,64));
 jgr_stage_mips_cache_begin(disc);assert(!mip_identity(disc,&capture.file,capture.gbix,64));
 capture.pixels=20000;jgr_stage_mips_capture(disc,&capture,image,encoded,NULL);assert(!mip_identity(disc,&capture.file,capture.gbix,64));
 capture.pixels=1024;image[3]=0;jgr_stage_mips_capture(disc,&capture,image,encoded,NULL);assert(mip_identity(disc,&capture.file,capture.gbix,64)->opaque==0);
 jgr_stage_mips_cache_end();assert(!mip_cache.slabs&&!mip_cache.count&&!mip_cache.disc);fclose(encoded);
 /* Optional metadata exhaustion is explicit, bounded, and leaves existing
  * alias order intact so the caller can choose its complete eager fallback. */
 MipAliases aliases={0};memset(&t,0,sizeof t);fail_realloc_size=64*sizeof(MipAlias);
 assert(mip_alias(&aliases,&t,2,16)==-1);assert(!aliases.rows&&!aliases.count&&!t.first);fail_realloc_size=0;
 jgr_stage_mips_test_limits(0,2);
 assert(!mip_alias(&aliases,&t,2,16));assert(!mip_alias(&aliases,&t,3,20));assert(mip_alias(&aliases,&t,4,24)==-1);
 assert(t.first==1&&t.last==2&&aliases.rows[0].next==2&&aliases.rows[1].next==0);free(aliases.rows);
 return 0;
}
'''

class MipsTests(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.tmp=tempfile.TemporaryDirectory(prefix='jgr-mips-');cls.work=Path(cls.tmp.name)
  cls.flags=['-std=c99','-D_XOPEN_SOURCE=700','-DJGR_STAGE_MIPS_TESTING','-O2','-ffp-contract=off','-Wall','-Wextra','-Werror','-I'+str(ROOT/'psp/src')]
  (cls.work/'unit.c').write_text(UNIT);cls.unit=cls.work/'unit'
  subprocess.run(['cc',*cls.flags,str(cls.work/'unit.c'),*[str(ROOT/'psp/src'/f'{n}.c') for n in ('portable_disc','portable_indexed','portable_convert')],'-lm','-o',str(cls.unit)],check=True)
  (cls.work/'harness.c').write_text(HARNESS);cls.exe=cls.work/'mips'
  subprocess.run(['cc',*cls.flags,str(cls.work/'harness.c'),*[str(ROOT/'psp/src'/f'{n}.c') for n in SOURCES],'-lm','-o',str(cls.exe)],check=True)
 @classmethod
 def tearDownClass(cls):cls.tmp.cleanup()
 def test_exact_twiddle_alias_opacity_quality_and_session_bound_fingerprints(self):
  subprocess.run([str(self.unit)],check=True,timeout=20)
 def run_fixture(self,stage,mode):
  gdi=os.environ.get('JGR_TEST_GDI');assets=os.environ.get('JGR_TEST_ASSETS')
  if not gdi or not assets:self.skipTest('Set JGR_TEST_GDI and JGR_TEST_ASSETS for supported-disc checks')
  result=subprocess.run([str(self.exe),gdi,str(Path(assets)/f'stage{stage}.jgs'),str(stage),str(self.work),mode],capture_output=True,timeout=180)
  self.assertEqual(result.returncode,0,result.stderr.decode())
  catalog={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
  row=catalog[f'stage{stage}.jgm'];self.assertEqual(len(result.stdout),row['bytes']);self.assertEqual(hashlib.sha256(result.stdout).hexdigest(),row['sha256'])
  self.assertFalse(list(self.work.glob('*.tmp')))
  return json.loads(result.stderr)
 def test_all_five_cold_and_captured_and_alias_exhaustion_are_exact(self):
  for stage in (1,2,3,5,6):
   with self.subTest(stage=stage):
    cold=self.run_fixture(stage,'cold');warm=self.run_fixture(stage,'capture');eager=self.run_fixture(stage,'fallback')
    self.assertEqual(cold['identity_hits'],0);self.assertGreater(warm['identity_hits'],0);self.assertGreater(warm['captured_before'],0)
    # Complete mip coverage can materialize every alias in both paths.
    self.assertLess(warm['base_encodes'],cold['base_encodes']);self.assertLessEqual(cold['lower_candidates'],eager['lower_candidates']);self.assertEqual(eager['eager_fallbacks'],1)
 def test_partial_missing_reset_and_other_disc_metadata_are_exact(self):
  for mode in ('partial','no-identity','reset','other-disc','failed-observer'):
   with self.subTest(mode=mode):
    stats=self.run_fixture(1,mode)
    if mode=='partial':self.assertEqual(stats['captured_before'],1)
    elif mode in ('no-identity','other-disc'):self.assertEqual(stats['identity_hits'],0)
 def test_psp_compile(self):
  cc=os.environ.get('PSP_CC') or shutil.which('psp-gcc')
  if not cc:self.skipTest('PSP compiler not configured')
  sdk=Path(os.environ.get('PSPSDK',Path(cc).resolve().parent.parent/'psp/sdk'))
  for name in ('portable_stage','portable_stage_derived'):
   subprocess.run([cc,'-I'+str(sdk/'include'),'-O2','-std=gnu99','-Wall','-Wextra','-Werror','-ffp-contract=off','-DJGR_PORTABLE_ASSETS=1','-include',str(ROOT/'psp/src/portable_assets.h'),'-c',str(ROOT/'psp/src'/f'{name}.c'),'-o',str(self.work/f'{name}.o')],check=True)
if __name__=='__main__':unittest.main()
