"""Native derived sidecar checks; real converted JGS inputs are opt-in fixtures.

JGR_TEST_ASSETS must contain the existing reviewed JGS/JRS reference banks.
This test does not claim the native base-stage provider generated those inputs.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import struct
import shutil
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
HARNESS=r'''
#define JGR_PORTABLE_ASSETS_IMPLEMENTATION 1
#include "portable_stage_derived.h"
#include <stdlib.h>
#include <string.h>
static size_t fail_malloc_bytes,fail_calloc_bytes;
static unsigned failures;
static void *watched;static unsigned watched_frees;
static void *case_malloc(size_t bytes)
{
    if(fail_malloc_bytes && bytes==fail_malloc_bytes) {
        fail_malloc_bytes=0;failures++;return NULL;
    }
    return malloc(bytes);
}
static void case_free(void *p){if(p && p==watched)watched_frees++;free(p);}
#if JGR_STAGE_RANK_ME
/* A stand-in for the Media Engine: the lent job runs when it is waited for.
 * worker_fault: 1 its rows are wrong, 2 it never finishes and is stopped
 * part of the way, 3 it changes the workspace's header, 4 it reports
 * failure, 5 it never finishes and stopping it cannot be confirmed. */
#include "portable_setup_me.h"
static int worker_fault,worker_off,worker_busy;
static JgrSetupMeWorker worker_function;static intptr_t worker_argument;
static JgrSetupMeRange worker_range;static unsigned worker_jobs;
int jgr_setup_me_available(void){return !worker_off;}
int jgr_setup_me_submit(JgrSetupMeWorker worker,intptr_t argument,const JgrSetupMeRange *ranges,unsigned count)
{
    if(worker_off || worker_busy || count!=1 || ((uintptr_t)ranges->address&63) || (ranges->bytes&63) ||
       ranges->flags!=(JGR_SETUP_ME_READ|JGR_SETUP_ME_WRITE) || (void *)argument!=ranges->address)return 0;
    worker_function=worker;worker_argument=argument;worker_range=*ranges;worker_busy=1;worker_jobs++;return 1;
}
int jgr_setup_me_wait(unsigned timeout_us,int *result)
{
    (void)timeout_us;if(!worker_busy)return JGR_SETUP_ME_CANCELLED;
    unsigned char *block=worker_range.address;uint32_t rows;memcpy(&rows,block+48,4);
    if(worker_fault==5)return JGR_SETUP_ME_PENDING;
    worker_busy=0;
    int value=worker_function(worker_argument);
    if(worker_fault==2) {
        /* Stopped: its tables and rows hold whatever it had reached. */
        for(size_t i=64;i<worker_range.bytes;i+=3)block[i]^=0x5a;
        uint32_t zero=0;memcpy(block+52,&zero,4);worker_off=1;return JGR_SETUP_ME_CANCELLED;
    }
    if(worker_fault==1)block[rows+5]^=1;
    if(worker_fault==3)block[8]^=1;
    *result=worker_fault==4 ? -1:value;return JGR_SETUP_ME_COMPLETE;
}
#endif
static void *case_calloc(size_t count,size_t size)
{
    if(fail_calloc_bytes && count*size==fail_calloc_bytes) {
        fail_calloc_bytes=0;failures++;return NULL;
    }
    return calloc(count,size);
}
#define malloc case_malloc
#define calloc case_calloc
#define free case_free
#include "portable_stage_derived.c"
#undef free
#undef calloc
#undef malloc
/* The file by way of a prepared city. `how` 0: its ranking written directly.
 * 1: ranked first, the file taken as an image, then ranked and written
 * again. 2: no memory for the ranking workspace, so the scan ranks.
 * 3: the ranking lent to the stand-in worker, with its fault. */
static int prepared(FILE *jgs,FILE *jrs,unsigned stage,int how,int fault)
{
    JgrStageVisibility *p=jgr_stage_visibility_prepare(jgs,jrs,stage);if(!p)return 5;
    size_t bytes=jgr_stage_visibility_bytes(p);unsigned char *image=malloc(bytes);FILE *again=tmpfile();
    if(!image || !again || !bytes)return 20;
    if(how==2) {
        if(!jgr_stage_visibility_fast(p))return 21;
        fail_malloc_bytes=p->rank->bytes;jgr_stage_visibility_free(p);rewind(jgs);rewind(jrs);
        p=jgr_stage_visibility_prepare(jgs,jrs,stage);
        if(!p || failures!=1 || jgr_stage_visibility_fast(p) || jgr_stage_visibility_image(p,image,bytes)!=-1)return 22;
    }
    if(how==1) {
        if(!jgr_stage_visibility_fast(p) || jgr_stage_visibility_image(p,image,bytes)!=-1)return 23;
        vis_rank(p->rank);
        if(jgr_stage_visibility_image(p,image,bytes-1)!=-1 || jgr_stage_visibility_image(p,image,bytes))return 24;
        jgr_stage_visibility_redo(p);
        if(p->rank->state || jgr_stage_visibility_image(p,image,bytes)!=-1)return 25;
        if(jgr_stage_visibility_write(p,again) || ftell(again)!=(long)bytes)return 26;
        rewind(again);
        for(size_t i=0;i<bytes;i++)if(fgetc(again)!=image[i])return 27;
        vis_rank(p->rank);if(jgr_stage_visibility_image(p,image,bytes))return 28;
        if(fwrite(image,1,bytes,stdout)!=bytes)return 29;
    }
#if JGR_STAGE_RANK_ME
    if(how==3) {
        worker_fault=fault;void *block=p->rank;watched=block;
        if(!block || !jgr_stage_visibility_lendable(p) || jgr_stage_visibility_lent(p) || !jgr_stage_visibility_lend(p))return 30;
        /* Lent: nothing of it can be written, copied, redone or lent again. */
        if(!jgr_stage_visibility_lent(p) || jgr_stage_visibility_lendable(p) || jgr_stage_visibility_lend(p) || worker_jobs!=1 ||
           jgr_stage_visibility_write(p,again)!=-1 || jgr_stage_visibility_image(p,image,bytes)!=-1)return 31;
        jgr_stage_visibility_redo(p);if(p->rank!=block || !p->lent)return 32;
        int state=jgr_stage_visibility_collect(p,1000);
        if(jgr_stage_visibility_lent(p) || jgr_stage_visibility_collect(p,1000))return 33;
        int expected=fault==0 || fault==1 ? 1:fault==5 ? -1:0;
        if(state!=expected)return 34;
        if(fault==5) {
            /* Never touched again, never released, and the scan ranks. */
            if(p->rank || jgr_stage_visibility_fast(p) || jgr_stage_visibility_lendable(p))return 35;
        } else if(p->rank!=block || (state==1)!=(p->rank->state==1))return 36;
        if(state==1) {
            if(jgr_stage_visibility_image(p,image,bytes) || fwrite(image,1,bytes,stdout)!=bytes)return 37;
        } else if(jgr_stage_visibility_write(p,stdout))return 38;
        jgr_stage_visibility_free(p);
        if(watched_frees!=(fault==5 ? 0u:1u))return 39;
        /* Freed while lent: collected first. */
        rewind(jgs);rewind(jrs);worker_fault=0;worker_off=0;worker_busy=0;p=jgr_stage_visibility_prepare(jgs,jrs,stage);
        if(!p || !jgr_stage_visibility_lend(p))return 40;
        watched=p->rank;watched_frees=0;jgr_stage_visibility_free(p);
        if(worker_busy || watched_frees!=1)return 41;
        free(image);fclose(again);return 0;
    }
#else
    (void)fault;
    if(jgr_stage_visibility_lendable(p) || jgr_stage_visibility_lend(p) || jgr_stage_visibility_lent(p) || jgr_stage_visibility_collect(p,0))return 42;
#endif
    if(how!=1 && jgr_stage_visibility_write(p,stdout))return 5;
    jgr_stage_visibility_free(p);free(image);fclose(again);
    return 0;
}
int main(int argc,char **argv) {
    if(argc!=5)return 2;unsigned stage=(unsigned)strtoul(argv[3],NULL,10);
    JgrDisc *disc=NULL;char error[192];
    if((!strcmp(argv[4],"mips") || !strcmp(argv[4],"love-mips")) && jgr_disc_open(&disc,argv[1],error,sizeof error)){fprintf(stderr,"%s\n",error);return 3;}
    FILE *jgs=fopen(argv[2],"rb");if(!jgs){jgr_disc_close(disc);return 4;}
    int result,low_memory=0;
    if(!strcmp(argv[4],"no-geometry-cache")) {
        unsigned char header[48];
        if(fread(header,1,sizeof header,jgs)!=sizeof header)return 8;
        fail_malloc_bytes=der_word(header+44)-der_word(header+36);low_memory=1;
    } else if(!strcmp(argv[4],"reclaim-geometry-cache")) {
        fail_calloc_bytes=VIS_MAX_PATCHES*sizeof(VPatch);low_memory=1;
    }
    if(!strcmp(argv[4],"mips"))result=jgr_stage_mips(disc,jgs,stage,stdout);
    else if(!strcmp(argv[4],"love-mips"))result=jgr_love_city_mips(disc,jgs,stdout);
    else {
        char path[2048];snprintf(path,sizeof path,"%s",argv[2]);size_t n=strlen(path);if(n<4)return 6;memcpy(path+n-3,"jrs",4);FILE *jrs=fopen(path,"rb");if(!jrs)return 7;
        if(!strcmp(argv[4],"prepared"))result=prepared(jgs,jrs,stage,0,0);
        else if(!strcmp(argv[4],"image"))result=prepared(jgs,jrs,stage,1,0);
        else if(!strcmp(argv[4],"scan")){result=prepared(jgs,jrs,stage,2,0);low_memory=1;}
        else if(!strncmp(argv[4],"worker-",7))result=prepared(jgs,jrs,stage,3,atoi(argv[4]+7));
        else result=jgr_stage_visibility(jgs,jrs,stage,stdout);
        fclose(jrs);
        if(result>5){fprintf(stderr,"%s: check %d\n",argv[4],result);return result;}
    }
    fclose(jgs);jgr_disc_close(disc);if(low_memory && failures!=1)return 9;return result ? 5:fflush(stdout)!=0;
}
'''
class DerivedTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory(prefix='jgr-native-derived-')
        cls.work=Path(cls.temp.name);harness=cls.work/'harness.c';harness.write_text(HARNESS)
        cls.exe=cls.work/'derived'
        subprocess.run(['cc','-std=c99','-D_XOPEN_SOURCE=700','-O2','-ffp-contract=off','-Wall','-Wextra','-Werror',
            '-I'+str(ROOT/'psp/src'),str(harness),
            str(ROOT/'psp/src/portable_disc.c'),str(ROOT/'psp/src/portable_indexed.c'),str(ROOT/'psp/src/portable_convert.c'),'-lm','-o',str(cls.exe)],check=True)
        # The same with the ranking hand-off compiled in and a stand-in worker.
        cls.worker_exe=cls.work/'derived-worker'
        subprocess.run(['cc','-std=c99','-D_XOPEN_SOURCE=700','-O2','-ffp-contract=off','-Wall','-Wextra','-Werror','-DJGR_STAGE_RANK_ME=1',
            '-I'+str(ROOT/'psp/src'),str(harness),
            str(ROOT/'psp/src/portable_disc.c'),str(ROOT/'psp/src/portable_indexed.c'),str(ROOT/'psp/src/portable_convert.c'),'-lm','-o',str(cls.worker_exe)],check=True)
    @classmethod
    def tearDownClass(cls):cls.temp.cleanup()
    @staticmethod
    def fnv(data):
        value=2166136261
        for b in data:value=((value^b)*16777619)&0xffffffff
        return value
    def fixture(self,triangles,alpha=False,moving=False,alias=False):
        objects=2 if alias else 1
        vertices=[p for triangle in triangles for p in triangle]
        ot,oo,ob=80,96,96+objects*32
        ov=ob+objects*16;oi=ov+len(vertices)*24;op=(oi+len(vertices)*2+15)&~15
        data=bytearray(op+1152)
        struct.pack_into('<4s11I',data,0,b'JGS1',1,objects,objects,len(vertices),len(vertices),ot,oo,ob,ov,oi,op)
        struct.pack_into('<4H2I',data,ot,16,8,0,0,op,op+1024)
        for i in range(objects):
            struct.pack_into('<4f4I',data,oo+i*32,50,0,50,80,i,1,2 if i else 0,1 if moving or alias else 0)
            struct.pack_into('<II4H',data,ob+i*16,0,0,len(vertices),len(vertices),0,int(alpha))
        for i,p in enumerate(vertices):
            struct.pack_into('<2fI3f',data,ov+i*24,0,0,0xffffffff,*p)
            struct.pack_into('<H',data,oi+i*2,i)
        records=1 if moving or alias else 0
        jrs=bytearray(32+16+32*records)
        struct.pack_into('<4s7I',jrs,0,b'JRS1',1,1,records,1,objects,objects,self.fnv(data[:ov]))
        if records:
            struct.pack_into('<4H3fHHfI',jrs,48,0,1,1,int(alias),0,0,0,0,(10 if moving==10 else 9) if moving else 1,160,0)
        source=self.work/'synthetic.jgs';source.write_bytes(data);source.with_suffix('.jrs').write_bytes(jrs)
        return source
    def visibility(self,path,good=True,mode='visibility'):
        result=subprocess.run([str(self.exe),'unused',str(path),'1',mode],capture_output=True,timeout=5)
        if good:self.assertEqual(result.returncode,0,result.stderr.decode())
        else:
            self.assertEqual(result.returncode,5,result.stderr.decode())
            self.assertEqual(result.stdout,b'')
        return result.stdout
    def test_visibility_only_certifies_closed_opaque_immutable_coverage(self):
        quad=[((0,0,0),(100,0,0),(100,0,100)),((0,0,0),(100,0,100),(0,0,100))]
        data=self.visibility(self.fixture(quad))
        self.assertEqual(struct.unpack_from('<I',data,8)[0],1)
        record=struct.unpack_from('<19fHH',data,36+24)
        self.assertEqual(record[-2:],(0,4))
        self.assertTrue(all(2<=record[i]<=98 for i in (0,2,3,5,6,8,9,11)))
        for kwargs in ({'alpha':True},{'moving':True},{'moving':10}):
            data=self.visibility(self.fixture(quad,**kwargs))
            self.assertEqual(struct.unpack_from('<I',data,8)[0],0)
        # Two independent islands in a plane must not create a blocker over
        # the unrendered gap between them.
        islands=quad+[tuple((x+300,y,z) for x,y,z in tri) for tri in quad]
        self.assertEqual(struct.unpack_from('<I',self.visibility(self.fixture(islands)),8)[0],0)
        # Repeated overlapping triangles are non-manifold, never a blocker.
        self.assertEqual(struct.unpack_from('<I',self.visibility(self.fixture(quad+quad)),8)[0],0)
    def test_visibility_streams_after_optional_and_required_allocation_failures(self):
        quad=[((0,0,0),(100,0,0),(100,0,100)),((0,0,0),(100,0,100),(0,0,100))]
        source=self.fixture(quad,alias=True)
        expected=self.visibility(source)
        for mode in ('no-geometry-cache','reclaim-geometry-cache'):
            with self.subTest(mode=mode):
                self.assertEqual(self.visibility(source,mode=mode),expected)

    def test_verified_lod_pair_shares_one_blocker(self):
        quad=[((0,0,0),(100,0,0),(100,0,100)),((0,0,0),(100,0,100),(0,0,100))]
        data=self.visibility(self.fixture(quad,alias=True))
        self.assertEqual(struct.unpack_from('<I',data,8)[0],1)
        self.assertEqual(struct.unpack_from('<HH',data,36+48+76),(0,4|(2<<3)))
    def test_bad_ownership_and_geometry_rejected(self):
        tri=[((0,0,0),(100,0,0),(100,0,100))]
        source=self.fixture(tri,moving=True)
        jrs=bytearray(source.with_suffix('.jrs').read_bytes());jrs[28]^=1;source.with_suffix('.jrs').write_bytes(jrs)
        self.visibility(source,False)
        source=self.fixture(tri);data=bytearray(source.read_bytes());at=struct.unpack_from('<I',data,40)[0]
        struct.pack_into('<H',data,at,999);source.write_bytes(data);self.visibility(source,False)
        source=self.fixture(tri);data=bytearray(source.read_bytes());at=struct.unpack_from('<I',data,36)[0]
        struct.pack_into('<I',data,at+12,0x7f800000);source.write_bytes(data);self.visibility(source,False)
    def test_psp_compile(self):
        compiler=os.environ.get('PSP_CC') or shutil.which('psp-gcc')
        if not compiler:self.skipTest('PSP compiler not configured')
        subprocess.run([compiler,'-O2','-std=gnu99','-Wall','-Wextra','-Werror','-ffp-contract=off',
            '-DJGR_PORTABLE_ASSETS=1','-include',str(ROOT/'psp/src/portable_assets.h'),
            '-c',str(ROOT/'psp/src/portable_stage_derived.c'),'-o',str(self.work/'derived.o')],check=True)
    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI') and os.environ.get('JGR_TEST_ASSETS'),'Original disc and reviewed JGS fixtures not configured')
    def test_authored_mips_match_catalog_from_reference_jgs(self):
        assets=Path(os.environ['JGR_TEST_ASSETS'])
        catalog={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
        jobs=[(n,'mips',f'stage{n}.jgm') for n in (1,2,3,5,6)]
        for stage,kind,name in [*jobs,(1,'love-mips','love_city.jgm')]:
            with self.subTest(asset=name):
                result=subprocess.run([str(self.exe),os.environ['JGR_TEST_GDI'],str(assets/f'stage{stage}.jgs'),str(stage),kind],capture_output=True)
                self.assertEqual(result.returncode,0,result.stderr.decode())
                expected=catalog[name]
                self.assertEqual(len(result.stdout),expected['bytes'])
                self.assertEqual(hashlib.sha256(result.stdout).hexdigest(),expected['sha256'])
    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI') and os.environ.get('JGR_TEST_ASSETS'),'Original disc and reviewed JGS fixtures not configured')
    def test_visibility_matches_catalog_from_reference_jgs_jrs(self):
        assets=Path(os.environ['JGR_TEST_ASSETS'])
        catalog={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
        for stage in (1,2,3,5,6):
            with self.subTest(stage=stage):
                result=subprocess.run([str(self.exe),os.environ['JGR_TEST_GDI'],str(assets/f'stage{stage}.jgs'),str(stage),'visibility'],capture_output=True)
                self.assertEqual(result.returncode,0,result.stderr.decode())
                expected=catalog[f'stage{stage}.jvo']
                if os.environ.get('JGR_DERIVED_DEBUG'):
                    Path(os.environ['JGR_DERIVED_DEBUG'],f'stage{stage}.jvo').write_bytes(result.stdout)
                self.assertEqual(len(result.stdout),expected['bytes'])
                self.assertEqual(hashlib.sha256(result.stdout).hexdigest(),expected['sha256'])
    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI') and os.environ.get('JGR_TEST_ASSETS'),'Original disc and reviewed JGS fixtures not configured')
    def test_prepared_visibility_matches_catalog_however_it_is_ranked(self):
        assets=Path(os.environ['JGR_TEST_ASSETS'])
        catalog={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
        for stage in (1,2,3,5,6):
            expected=catalog[f'stage{stage}.jvo']
            # The skipping ranking, the file as an image, and the scan when
            # the ranking workspace cannot be had.
            for mode in ('prepared','image','scan'):
                with self.subTest(stage=stage,mode=mode):
                    result=subprocess.run([str(self.exe),'unused',str(assets/f'stage{stage}.jgs'),str(stage),mode],capture_output=True)
                    self.assertEqual(result.returncode,0,result.stderr.decode())
                    self.assertEqual(len(result.stdout),expected['bytes'])
                    self.assertEqual(hashlib.sha256(result.stdout).hexdigest(),expected['sha256'])
    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI') and os.environ.get('JGR_TEST_ASSETS'),'Original disc and reviewed JGS fixtures not configured')
    def test_lent_ranking_is_kept_only_from_a_worker_that_finished_in_order(self):
        assets=Path(os.environ['JGR_TEST_ASSETS'])
        catalog={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
        for stage in (5,6):
            reference=(assets/f'stage{stage}.jvo').read_bytes()
            self.assertEqual(hashlib.sha256(reference).hexdigest(),catalog[f'stage{stage}.jvo']['sha256'])
            # Finished; stopped part of the way; header changed; reported
            # failure; could not be stopped. Each ends in the same file.
            for fault in (0,2,3,4,5):
                with self.subTest(stage=stage,fault=fault):
                    result=subprocess.run([str(self.worker_exe),'unused',str(assets/f'stage{stage}.jgs'),str(stage),f'worker-{fault}'],capture_output=True)
                    self.assertEqual(result.returncode,0,result.stderr.decode())
                    self.assertEqual(result.stdout,reference)
            # Wrong rows from a worker that otherwise finished in order are
            # not told apart here: the installer checks the file's checksum
            # before it writes a lent ranking.
            result=subprocess.run([str(self.worker_exe),'unused',str(assets/f'stage{stage}.jgs'),str(stage),'worker-1'],capture_output=True)
            self.assertEqual(result.returncode,0,result.stderr.decode())
            self.assertEqual(len(result.stdout),len(reference))
            self.assertEqual(sum(a!=b for a,b in zip(result.stdout,reference)),1)
if __name__=='__main__':unittest.main()
