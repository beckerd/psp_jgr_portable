"""Native JGS prop-bank geometry/bounds/palette parity from the original disc."""
import ctypes as C
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
class Stage(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.temp=tempfile.TemporaryDirectory(prefix='jgr-stage-');cls.work=Path(cls.temp.name)
  bridge=cls.work/'bridge.c';bridge.write_text('''#include "portable_stage.h"
int stage(const char *gdi,unsigned stage,const char *cache,const char *output){
 JgrDisc *d=0;char error[256];if(jgr_disc_open(&d,gdi,error,sizeof error))return -1;
 FILE *f=fopen(output,"wb");int r=f?jgr_stage_objects(d,stage,cache,f):-1;
 if(f && fclose(f))r=-1;jgr_disc_close(d);return r;}
int city(const char *gdi,unsigned stage,const char *cache,const char *output,const char *ownership){
 JgrDisc *d=0;char error[256];if(jgr_disc_open(&d,gdi,error,sizeof error))return -1;
 FILE *f=fopen(output,"w+b"),*g=fopen(ownership,"w+b");int r=f&&g?jgr_stage_city_geometry(d,stage,cache,f,g):-1;
 if(f&&fclose(f))r=-1;if(g&&fclose(g))r=-1;jgr_disc_close(d);return r;}
int surface(const char *gdi,const char *output){
 JgrDisc *d=0;char error[256];if(jgr_disc_open(&d,gdi,error,sizeof error))return -1;
 FILE*f=fopen(output,"wb");int r=f?jgr_stage_surface(d,f):-1;
 if(f&&fclose(f))r=-1;jgr_disc_close(d);return r;}
int tunnel(const char *gdi,const char *cache,const char *geometry,const char *output){
 JgrDisc *d=0;char error[256];if(jgr_disc_open(&d,gdi,error,sizeof error))return -1;
 FILE *f=fopen(geometry,"rb"),*g=fopen(output,"w+b");int r=f&&g?jgr_stage_tunnel_materials(d,cache,f,g):-1;
 if(f)fclose(f);if(g)fclose(g);jgr_disc_close(d);return r;}
''')
  names=('portable_stage','portable_stage_pack','portable_scratch','portable_models','portable_disc','portable_convert','portable_indexed')
  subprocess.run(['cc','-std=gnu99','-O2','-ffp-contract=off','-Wall','-Wextra','-Werror','-shared','-fPIC',
    '-DJGR_STAGE_STATS='+str(int(os.environ.get('JGR_TEST_STAGE_STATS','0'))),
    '-I'+str(ROOT/'psp/src'),str(bridge),*[str(ROOT/'psp/src'/(n+'.c')) for n in names],'-lm','-o',str(cls.work/'native.so')],check=True)
  cls.lib=C.CDLL(str(cls.work/'native.so'));cls.lib.stage.argtypes=[C.c_char_p,C.c_uint,C.c_char_p,C.c_char_p]
  cls.lib.tunnel.argtypes=[C.c_char_p]*4
  cls.lib.city.argtypes=[C.c_char_p,C.c_uint,C.c_char_p,C.c_char_p,C.c_char_p]
  cls.lib.surface.argtypes=[C.c_char_p,C.c_char_p]
  cls.lib.jgr_stage_objects.argtypes=[C.c_void_p,C.c_uint,C.c_char_p,C.c_void_p]
 @classmethod
 def tearDownClass(cls):cls.temp.cleanup()
 def test_invalid_stage_rejected(self):
  for stage in (0,4,7,0xffffffff):self.assertEqual(self.lib.jgr_stage_objects(None,stage,None,None),-1)
 def test_original_stage_banks(self):
  source=os.environ.get('JGR_TEST_GDI')
  if not source:self.skipTest('Set JGR_TEST_GDI to the supported original disc')
  catalog={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
  report=[]
  for stage in (1,2,3,5,6):
   name=f'stage{stage}_obj.jgs';output=self.work/name
   with self.subTest(stage=stage):
    self.assertEqual(self.lib.stage(os.fsencode(source),stage,os.fsencode(self.work),os.fsencode(output)),0)
    data=output.read_bytes();self.assertEqual(len(data),catalog[name]['bytes'])
    self.assertEqual(hashlib.sha256(data).hexdigest(),catalog[name]['sha256'])
    self.assertFalse(list(self.work.glob('jgs-setup-*.tmp')))
    report.append({'asset':name,'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest(),'exact':True})
  if os.environ.get('JGR_STAGE_REPORT'):
   Path(os.environ['JGR_STAGE_REPORT']).write_text(json.dumps({'source':'native original-disc reads','files':report},indent=2)+'\n')
 def test_original_water_animation(self):
  source=os.environ.get('JGR_TEST_GDI')
  if not source:self.skipTest('Set JGR_TEST_GDI to the supported original disc')
  expected=next(r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files'] if r['path']=='kogane_surface.bin')
  out=self.work/'kogane_surface.bin'
  self.assertEqual(self.lib.surface(os.fsencode(source),os.fsencode(out)),0)
  data=out.read_bytes();self.assertEqual((len(data),hashlib.sha256(data).hexdigest()),(expected['bytes'],expected['sha256']))
 def test_original_city_near_far(self):
  source=os.environ.get('JGR_TEST_GDI')
  if not source:self.skipTest('Set JGR_TEST_GDI to the supported original disc')
  # Authored face output before the rigid prop layer; whole-game source
  # triangle/UV/winding parity is checked by city_mesh_audit.py.
  expected={'stage1.jgs': (6322864, '8e5a854a7cc7202f315c06c82e06f3f50bd076715a166e7b81743f67da1e68ca'), 'stage1.jrs': (32208, '3800fac5da8e40d8b69612f18ab14d29f9c683a4a27bf0f4fdac0b139a22f4ce'), 'stage2.jgs': (5799088, '411ac6288f99c1ff9e74e270c12e14226763660aee74c6fad9173f63d84fa7f5'), 'stage2.jrs': (40448, '5ca6ab8ac7650690d7011aecdc85fdd45adda4216713fca004158676102bdc08'), 'stage3.jgs': (5917040, '4fb6a940f410de2f430ec38c6f0aa0a8adcb6add2d324b61d3bdee6d284428aa'), 'stage3.jrs': (39904, 'be8677ae1d30ede2b948088a3ff2bb284be67a70398baafb9393ef6e71c7e03d'), 'stage5.jgs': (3440784, 'b2a3aafcb130fa43284ba1a192c20c2cbb7f460eb08206424e76d204213b542f'), 'stage5.jrs': (17072, '59a7afa2710391e6b50f7b2f12bd9b165477ba7cfc027a3611d7ce640b943c58'), 'stage6.jgs': (2609488, 'bc830d2daf84f363b5e17790a76dcde49b2221420bb0d23656b35a11f66484fd'), 'stage6.jrs': (5392, '27ca11166bea55e8a038733d967363b00b99a8bbe6cfa47f9500291fc34821a7')}
  for stage in (1,2,3,5,6):
   with self.subTest(stage=stage):
    geometry=self.work/f'stage{stage}.jgs';ownership=geometry.with_suffix('.jrs')
    self.assertEqual(self.lib.city(os.fsencode(source),stage,os.fsencode(self.work),os.fsencode(geometry),os.fsencode(ownership)),0)
    self.assertEqual(geometry.read_bytes()[72:80],bytes((74,71,65,49,stage,2,0,0)))
    for p in (geometry,ownership):
     data=p.read_bytes();self.assertEqual((len(data),hashlib.sha256(data).hexdigest()),expected[p.name])
    self.assertFalse(list(self.work.glob('jgs-*.tmp')))
 def test_original_powerline_endpoints_poles_and_subdivision(self):
  """Original 039558/048580 TRS, independently applied to disc vertices.

  Check every wire/pole instance and both LODs, not just output checksums.
  Long spans retain authored faces; the runtime guard clipper handles them.
  """
  source=os.environ.get('JGR_TEST_GDI')
  if not source:self.skipTest('Set JGR_TEST_GDI to the supported original disc')
  import math
  import struct
  import sys
  from disc import Disc
  sys.path.insert(0,str(ROOT/'decompile/tools'))
  import ninjalib as nl
  import stage_render_assets as sr
  def authored(point,record):
   x,y,z=(point[k]*record['scale'][k] for k in range(3))
   ax,ay,az=(a*math.tau/65536 for a in record['ang'])
   y,z=y*math.cos(ax)-z*math.sin(ax),y*math.sin(ax)+z*math.cos(ax)
   x,z=x*math.cos(ay)+z*math.sin(ay),-x*math.sin(ay)+z*math.cos(ay)
   x,y=x*math.cos(az)-y*math.sin(az),x*math.sin(az)+y*math.cos(az)
   return tuple(v+record['pos'][k] for k,v in enumerate((x,y,z)))
  with Disc(Path(source)) as disc:
   e=disc.entry('1ST_READ.BIN');exe=disc.extent(e.lba,e.size)
   for stage,types,expected_count in ((2,{23,24,25,26,27,70},95),(3,{7,95},29)):
    e=disc.entry(f'JETRADIO/STAGE{stage}.AFS')
    offset,size=struct.unpack_from('<II',disc.extent(e.lba,2048),8)
    self.assertEqual(offset%2048,0)
    s=sr.Source.__new__(sr.Source);s.exe=exe;s.data=disc.extent(e.lba+offset//2048,size)
    s.image=bytearray(sr.SB-sr.EB+len(s.data));s.image[:len(exe)]=exe;s.image[sr.SB-sr.EB:]=s.data
    bank=self.work/f'powerlines{stage}.jgs';ownership=bank.with_suffix('.jrs')
    self.assertEqual(self.lib.city(os.fsencode(source),stage,os.fsencode(self.work),os.fsencode(bank),os.fsencode(ownership)),0)
    data,meta=bank.read_bytes(),ownership.read_bytes()
    _,_,ns,nr,*_=struct.unpack_from('<4s7I',meta)
    records={}
    for i in range(nr):
     row=struct.unpack_from('<4H3fHHfI',meta,32+16*ns+32*i);records[row[-1]]=row
    ot,oo,ob,ov,oi,op=struct.unpack_from('<6I',data,24)
    table,near,far,stride,count,_=sr.TABLES[stage]['F']
    placements=[r for r in s.records(table,ns,stride,count) if r['pid'] in types]
    self.assertEqual(len(placements),expected_count)
    for record in placements:
     for lod,root_table in enumerate((near,far)):
      if not root_table:continue
      first,n=records[record['address']][lod*2:lod*2+2]
      if not n:continue
      with self.subTest(stage=stage,address=hex(record['address']),lod=lod):
       actual=[]
       for obj in range(first,first+n):
        center=struct.unpack_from('<4f',data,oo+32*obj)
        fb,nb=struct.unpack_from('<2I',data,oo+32*obj+16)
        for batch in range(fb,fb+nb):
         fv,fi,nv,ni,_,_=struct.unpack_from('<II4H',data,ob+16*batch)
         points=[struct.unpack_from('<3f',data,ov+24*(fv+i)+12) for i in range(nv)];actual.extend(points)
         self.assertTrue(all(math.dist(p,center[:3])<=center[3]+.001 for p in points))
         ids=struct.unpack_from('<'+'H'*ni,data,oi+fi*2)
         self.assertEqual(ni%3,0)
         self.assertTrue(all(index<nv for index in ids))
       root=s.words(root_table+record['pid']*4)[0];cache={};verified=0
       for node,matrix in sr.tree(s,root,sr.IDENTITY):
        if not node['model'] or node['ev']&8:continue
        vl,pl=s.words(node['model'],2)
        if not vl or not pl:continue
        cache.update(nl.parse_vlist(s.image,vl-sr.EB))
        used={i for _,_,_,tri in nl.parse_plist(s.image,pl-sr.EB) for i,_ in tri}
        for i in used:
         point=authored(nl.xform(matrix,cache[i][0]),record)
         self.assertLess(min(math.dist(point,p) for p in actual),.001)
         verified+=1
       self.assertGreater(verified,0)
 def test_tunnel_authored_material_capture(self):
  source,assets=os.environ.get('JGR_TEST_GDI'),os.environ.get('JGR_TEST_ASSETS')
  if not source or not assets:self.skipTest('Private original disc and final geometry not supplied')
  import struct
  geometry=Path(assets)/'stage2.jgs';output=self.work/'tunnel.raw'
  self.assertEqual(self.lib.tunnel(os.fsencode(source),os.fsencode(self.work),os.fsencode(geometry),os.fsencode(output)),0)
  raw=output.read_bytes();self.assertEqual(len(raw),52)
  jsd=(Path(assets)/'source_data_ptr_kogane_tunnel_materials.jsd').read_bytes()
  self.assertEqual(raw,jsd[-52:]);self.assertFalse(list(self.work.glob('tunnel-setup-*.tmp')))
  # A verified final geometry material must agree with every captured source strip.
  invalid=self.work/'wrong.jgs';data=bytearray(geometry.read_bytes());batch=struct.unpack_from('<H',raw)[0];at=struct.unpack_from('<I',data,32)[0]+batch*16+12;data[at]^=1;invalid.write_bytes(data)
  self.assertEqual(self.lib.tunnel(os.fsencode(source),os.fsencode(self.work),os.fsencode(invalid),os.fsencode(output)),-1)
if __name__=='__main__':unittest.main()
