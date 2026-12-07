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
 def test_grind_city_sampler_cache(self):
  source=os.environ.get('JGR_TEST_GDI')
  if not source:self.skipTest('Set JGR_TEST_GDI to the supported original disc')
  import struct
  geometry=self.work/'address-stage6.jgs';owners=self.work/'address-stage6.jrs'
  self.assertEqual(self.lib.city(os.fsencode(source),6,os.fsencode(self.work),os.fsencode(geometry),os.fsencode(owners)),0)
  cache=(self.work/'grind-city-address.bin').read_bytes()
  magic,key,count,checksum=struct.unpack_from('<4sIII',cache)
  self.assertEqual((magic,key,count),(b'SCW1',struct.unpack_from('<I',owners.read_bytes(),28)[0],1795))
  value=2166136261
  for b in cache[16:]:value=(value^b)*16777619&0xffffffff
  self.assertEqual(checksum,value)
  rows=list(struct.iter_unpack('<HBB',cache[16:]))
  self.assertEqual(len(rows),count)
  self.assertEqual(sum(bool(mask and not mask&(mask-1)) for mask,_,_ in rows),1597)
  self.assertEqual(sum(bool(mask&(mask-1)) for mask,_,_ in rows),140)
  self.assertEqual(sum(bool(equiv&128) for _,_,equiv in rows),23)
  runs={i:rule&63 for i,(mask,_,rule) in enumerate(rows) if mask==5 and rule&0xc0==0x40}
  self.assertEqual(runs,{465:2,928:2,929:2,1727:4,1728:2})
  self.assertEqual(hashlib.sha256(cache).hexdigest(),'4395967d6e86d7ae6ee985ea0699e5d9645bd255d6c214a15c0dd76101333797')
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
  expected={'stage1.jgs': (6289952, '906ce1af5cf1d4c2e207e56069e7ca299e0138272b29bacaa98aeab505d9f92c'), 'stage1.jrs': (32208, '167c276f2a421c02bee807eb846c8dc49d280117336fa485fbfa26c4cc7182e9'), 'stage2.jgs': (5798320, 'd157e7ed11de312488e65cb7aa9ffb3f8cb089efabbd12ad556d6c1d102df863'), 'stage2.jrs': (40448, 'cc3b0ea540e6fcf99990b3d51f466f61a26d9d577b0278370e1d48195d3200a4'), 'stage3.jgs': (5914016, '080c94c7ea3009e422a641b3c9308ca146c98f4a8fb6c54150d7a32c77bf46ea'), 'stage3.jrs': (39904, '2dec54f17c4dc0a86c2b066a0f832acfef4e1cf57c95af1bfb39c1aa5f28991e'), 'stage5.jgs': (3438816, 'b3fe3a3029357d7feadc86743726433a72bb29d54ca071bc87267dd774872608'), 'stage5.jrs': (17072, '14ea60917b0943dce6c82f458dd8c9add3304a5d6226f8160508499af4f2d2e7'), 'stage6.jgs': (2698832, '424ff304d413966c7fa7d683ccf4099904bbdf7bb278e978045c204f95db72a7'), 'stage6.jrs': (14960, '599be4e1e658e0e8b809b5444d729f7b0a1bc5c39a77a83ce14ef87b693eb3fd')}
  for stage in (1,2,3,5,6):
   with self.subTest(stage=stage):
    geometry=self.work/f'stage{stage}.jgs';ownership=geometry.with_suffix('.jrs')
    self.assertEqual(self.lib.city(os.fsencode(source),stage,os.fsencode(self.work),os.fsencode(geometry),os.fsencode(ownership)),0)
    self.assertEqual(geometry.read_bytes()[72:80],bytes((74,71,65,49,stage,2,0,0)))
    for p in (geometry,ownership):
     data=p.read_bytes();self.assertEqual((len(data),hashlib.sha256(data).hexdigest()),expected[p.name])
    self.assertFalse(list(self.work.glob('jgs-*.tmp')))
 def test_original_powerline_endpoints_poles_and_subdivision(self):
  self.check_original_placements(((2,'F',{23,24,25,26,27,70},95),(3,'F',{7,95},29)))
 def test_original_benten_light_strings(self):
  self.check_original_placements(((3,'DYN',{1},35),))
 def test_original_kogane_wall_panels(self):
  # Three of these thirteen placements combine rotations on multiple axes.
  self.check_original_placements(((2,'BLD',{236,238,239},13),))
 def test_original_kogane_warehouses_and_steel(self):
  self.check_original_placements(((2,'IT',{95,96,99,100},38),))
 def check_original_placements(self,cases):
  """Apply the original placement operations independently to disc vertices."""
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
   for stage,tag,types,expected_count in cases:
    e=disc.entry(f'JETRADIO/STAGE{stage}.AFS')
    offset,size=struct.unpack_from('<II',disc.extent(e.lba,2048),8)
    self.assertEqual(offset%2048,0)
    s=sr.Source.__new__(sr.Source);s.exe=exe;s.data=disc.extent(e.lba+offset//2048,size)
    s.image=bytearray(sr.SB-sr.EB+len(s.data));s.image[:len(exe)]=exe;s.image[sr.SB-sr.EB:]=s.data
    bank=self.work/f'placements{stage}.jgs';ownership=bank.with_suffix('.jrs')
    if not bank.exists():
     self.assertEqual(self.lib.city(os.fsencode(source),stage,os.fsencode(self.work),os.fsencode(bank),os.fsencode(ownership)),0)
    data,meta=bank.read_bytes(),ownership.read_bytes()
    _,_,ns,nr,*_=struct.unpack_from('<4s7I',meta)
    records={}
    for i in range(nr):
     row=struct.unpack_from('<4H3fHHfI',meta,32+16*ns+32*i);records[row[-1]]=row
    ot,oo,ob,ov,oi,op=struct.unpack_from('<6I',data,24)
    table,near,far,stride,count,_=sr.TABLES[stage][tag]
    placements={r['address']:r for r in s.records(table,ns,stride,count) if r['pid'] in types}
    self.assertEqual(len(placements),expected_count)
    for record in placements.values():
     for lod,root_table in enumerate((near,far)):
      if not root_table:continue
      first,n=records[record['address']][lod*2:lod*2+2]
      if tag=='DYN':self.assertEqual(n,1)
      if not n:continue
      with self.subTest(stage=stage,address=hex(record['address']),lod=lod):
       actual=[]
       for obj in range(first,first+n):
        center=struct.unpack_from('<4f',data,oo+32*obj)
        fb,nb=struct.unpack_from('<2I',data,oo+32*obj+16)
        for batch in range(fb,fb+nb):
         fv,fi,nv,ni,texture,_=struct.unpack_from('<II4H',data,ob+16*batch)
         if tag=='DYN':self.assertEqual((nb,ni,texture),(1,72,0))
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
