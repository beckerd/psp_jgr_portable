"""Native authored Grind Square light-band JGS conversion."""
import ctypes as C
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib
ROOT=Path(__file__).resolve().parents[2]
class GrindConvert(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.tmp=tempfile.TemporaryDirectory(prefix='jgr-grind-convert-');cls.work=Path(cls.tmp.name)
  bridge=cls.work/'bridge.c';bridge.write_text('''#include "portable_grind_convert.h"
int run(const char*gdi,const char*cache,const char*output,int love){JgrDisc*d=0;char error[256];if(jgr_disc_open(&d,gdi,error,sizeof error))return -1;FILE*f=fopen(output,"w+b");int r=f?(love==2?jgr_grind_source_mips(d,cache,f):love?jgr_love_source_mips(d,cache,f):jgr_grind_lights(d,cache,f)):-1;if(f)fclose(f);jgr_disc_close(d);return r;}''')
  names=('portable_grind_convert','portable_stage','portable_stage_pack','portable_models','portable_disc','portable_convert','portable_indexed','portable_scratch')
  subprocess.run(['cc','-std=gnu99','-O2','-ffp-contract=off','-shared','-fPIC','-I'+str(ROOT/'psp/src'),str(bridge),*[str(ROOT/'psp/src'/(n+'.c')) for n in names],'-lm','-o',str(cls.work/'native.so')],check=True)
  cls.lib=C.CDLL(str(cls.work/'native.so'));cls.lib.run.argtypes=[C.c_char_p]*3+[C.c_int]
  cls.lib.jgr_grind_lights.argtypes=[C.c_void_p,C.c_char_p,C.c_void_p]
 @classmethod
 def tearDownClass(cls):cls.tmp.cleanup()
 def test_missing_arguments(self):self.assertEqual(self.lib.jgr_grind_lights(None,None,None),-1)
 @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'),'Private original input not supplied')
 def test_native_grind_lights(self):
  path=self.work/'grind_lights.jgs';self.assertEqual(self.lib.run(os.fsencode(os.environ['JGR_TEST_GDI']),os.fsencode(self.work),os.fsencode(path),0),0)
  data=path.read_bytes();catalog=json.loads((ROOT/'tools/portable/asset_catalog.json').read_text());expected=next(r for r in catalog['files'] if r['path']==path.name)
  self.assertEqual(len(data),expected['bytes']);self.assertEqual(hashlib.sha256(data).hexdigest(),expected['sha256']);self.assertFalse(list(self.work.glob('jgs-setup-*.tmp')))
  centers=(self.work/'grind_light_centers.bin').read_bytes()
  self.assertEqual(len(centers),580)
  magic,bank,count,checksum=struct.unpack_from('<4sIII',centers)
  self.assertEqual((magic,bank,count),(b'GLC1',0x4894d2f2,47))
  h=2166136261
  for b in centers[16:]:h=((h^b)*16777619)&0xffffffff
  self.assertEqual(h,checksum)
  objects=struct.unpack_from('<I',data,28)[0];displacements=[]
  for i,center in enumerate(struct.iter_unpack('<3f',centers[16:])):
   x,y,z,r=struct.unpack_from('<4f',data,objects+i*32)
   distance=sum((a-b)**2 for a,b in zip(center,(x,y,z)))**.5
   self.assertLessEqual(distance,r+.001);displacements.append(distance)
  self.assertGreater(max(displacements),64)
  if os.environ.get('JGR_GRIND_REPORT'):Path(os.environ['JGR_GRIND_REPORT']).write_text(json.dumps(dict(kind='native-disc-grind-light-parity',files=[expected]),indent=2)+'\n')
 @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_GDI'),
                      'Original disc and installed model palettes required')
 def test_love_attack_model_mips_match_catalog(self):
  output=self.work/'love_prop_mips.bin'
  self.assertEqual(self.lib.run(os.fsencode(os.environ['JGR_TEST_GDI']),os.fsencode(os.environ['JGR_TEST_ASSETS']),
                                os.fsencode(output),1),0)
  payload=output.read_bytes()
  self.assertEqual(struct.unpack_from('<4sII',payload),(b'LSM1',55,len(payload)))
  catalog=json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())
  row=next(row for row in catalog['files'] if row['path']==output.name)
  self.assertEqual(hashlib.sha256(payload).hexdigest(),row['sha256'])
 @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_GDI'),
                      'Original disc and installed model palettes required')
 def test_grind_square_pages_derive_from_the_installed_models(self):
  output=self.work/'grind-source-mips.bin'
  self.assertEqual(self.lib.run(os.fsencode(os.environ['JGR_TEST_GDI']),os.fsencode(os.environ['JGR_TEST_ASSETS']),
                                os.fsencode(output),2),0)
  payload=output.read_bytes()
  catalog=json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())
  row=next(row for row in catalog['files'] if row['path']==output.name)
  self.assertEqual((len(payload),zlib.crc32(payload),hashlib.sha256(payload).hexdigest()),
                   (row['bytes'],row['crc32'],row['sha256']))
  magic,count,size=struct.unpack_from('<4sII',payload)
  self.assertEqual((magic,count,size),(b'GSM1',10,len(payload)))
  end=12+20*count;widths=[]
  for i in range(count):
   key,width,offset,nbytes,checksum=struct.unpack_from('<5I',payload,12+20*i)
   # every image under the base, in the bytes the game expects for its width
   self.assertEqual((offset,nbytes),(end,{256:22144,128:5888,64:1792}[width]))
   h=2166136261
   for b in payload[offset:offset+nbytes]:h=((h^b)*16777619)&0xffffffff
   self.assertEqual(h,checksum);end+=nbytes;widths.append(width)
  self.assertEqual(end,len(payload))
  self.assertEqual(sorted(widths),[64]*2+[128]*4+[256]*4)
if __name__=='__main__':unittest.main()
