"""Original Grind Square sign placements, meshes, motion clocks and UV edits."""
import ctypes as C
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import model_recipes
from test_model_recipes import DRIVER

ROOT = Path(__file__).resolve().parents[2]


class GrindSigns(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='jgr-grind-signs-')
        cls.work = Path(cls.temp.name)
        bridge = cls.work/'bridge.c'
        bridge.write_text('''#include "portable_grind_convert.h"
#include "grind_signs_format.h"
int convert(const char *gdi,const char *out){JgrDisc*d=0;char e[256];if(jgr_disc_open(&d,gdi,e,sizeof e))return -1;FILE*f=fopen(out,"wb");int r=f?jgr_grind_signs(d,f):-1;if(f)fclose(f);jgr_disc_close(d);return r;}
void step(unsigned *state,unsigned period,const GrindSignKey *keys,unsigned count){GrindSignType t={0};t.period=period;t.keys=count;grind_sign_uv_step((GrindSignClock*)state,&t,keys);}
''')
        sources = ('portable_grind_convert','portable_stage','portable_stage_pack','portable_models','portable_disc','portable_convert','portable_indexed','portable_scratch')
        subprocess.run(['cc','-std=gnu99','-O2','-ffp-contract=off','-Wall','-Wextra','-Werror','-shared','-fPIC','-I'+str(ROOT/'psp/src'),str(bridge),*[str(ROOT/'psp/src'/(n+'.c')) for n in sources],'-lm','-o',str(cls.work/'signs.so')],check=True)
        cls.lib = C.CDLL(str(cls.work/'signs.so'))
        cls.lib.convert.argtypes = [C.c_char_p,C.c_char_p]
        cls.lib.step.argtypes = [C.c_void_p,C.c_uint,C.c_void_p,C.c_uint]

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_uv_clock_wrap_retains_displacement_and_simultaneous_keys(self):
        keys = C.create_string_buffer(struct.pack('<IiiIiiIii',0,3,-1,1,32767,0,1,2,1))
        state = (C.c_int32*4)()
        self.lib.step(state,3,keys,3)
        self.assertEqual(tuple(state),(1,1,3,-1))
        self.lib.step(state,3,keys,3)
        self.assertEqual(tuple(state),(2,3,-32764,0))
        self.lib.step(state,3,keys,3)
        self.assertEqual(tuple(state),(0,0,-32764,0))
        self.lib.step(state,3,keys,3)
        self.assertEqual(tuple(state),(1,1,-32761,-1))

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'),'Original disc not supplied')
    def test_original_placements_meshes_motion_and_shared_uv_clocks(self):
        from disc import Disc
        sys.path.insert(0,str(ROOT/'decompile/tools'))
        import stage_render_assets as sr
        import ninjalib as nl
        path = Path(os.environ['JGR_TEST_GDI'])
        with Disc(path) as disc:
            file = disc.entry('1ST_READ.BIN');exe = disc.extent(file.lba,file.size)
            file = disc.entry('JETRADIO/STAGE6.AFS')
            offset,size = struct.unpack_from('<2I',disc.extent(file.lba,16),8)
            skip = offset%2048;bank = disc.extent(file.lba+offset//2048,skip+size)[skip:]
        s = sr.Source.__new__(sr.Source);s.exe,s.data=exe,bank
        s.image=bytearray(sr.SB-sr.EB+len(bank));s.image[:len(exe)]=exe;s.image[sr.SB-sr.EB:]=bank
        metadata=self.work/'grind_signs.bin'
        self.assertEqual(self.lib.convert(os.fsencode(path),os.fsencode(metadata)),0)
        data=metadata.read_bytes();head=struct.unpack_from('<4s7I',data)
        self.assertEqual(head,(b'GSN1',2,20,31,1708,36,50,0))
        types=[struct.unpack_from('<7I',data,100+28*i) for i in range(20)]
        self.assertEqual({kind for kind,near,far,_,_,_,keys in types if keys and near==far},{12,17,19,32})
        originals=[r for r in s.records(0x8c20ae08,81,52,36) if r['pid'] in {t[0] for t in types}]
        self.assertEqual(len(originals),31)
        for i,original in enumerate(originals):
            at=660+40*i;kind,sector=struct.unpack_from('<2H',data,at)
            self.assertEqual(types[kind][0],original['pid'])
            self.assertEqual(sector,original['sector'])
            source=original['address']-sr.SB+4
            self.assertEqual(data[at+4:at+40],bank[source:source+36])
        self.assertEqual(data[32:64],exe[0x2018a4-0x10000:0x2018a4-0x10000+32])
        self.assertEqual(data[64:100],exe[0x2022c4-0x10000:0x2022c4-0x10000+36])
        for kind,near,far,texture,period,first,count in types:
            if not count:continue
            literal={12:0x8c0f529c,17:0x8c0f52ec,19:0x8c0f530c,32:0x8c0f53a8}[kind]
            descriptor=s.words(literal)[0];track=s.words(descriptor)[0]
            slot,keyptr,n,clock=s.words(track,4);self.assertEqual(n,count)
            sourcekeys=[struct.unpack_from('<2f2I',exe,keyptr-sr.EB+16*k) for k in range(n)]
            times=[];total=0
            for u,v,duration,_ in sourcekeys:total+=duration;times.append((total,int(u),int(v)))
            actual=[struct.unpack_from('<Iii',data,1900+(first+k)*12) for k in range(count)]
            self.assertEqual(actual,times);self.assertEqual(period,total+1)
            raw=C.create_string_buffer(data[1900+first*12:1900+(first+count)*12]);state=(C.c_int32*4)()
            u=v=0;visible=sum(r['pid']==kind for r in originals)
            # Multiple instances mutate one descriptor/mesh, and culled
            # frames do not advance it. Compare several complete periods.
            for frame in range(1200):
                for instance in range(visible):
                    if (frame+instance)%5==0:continue
                    for time,du,dv in times:
                        if time==clock:u=C.c_int16(u+du).value;v=C.c_int16(v+dv).value
                    clock=(clock+1)%period
                    self.lib.step(state,period,raw,count)
                    self.assertEqual((state[0],state[2],state[3]),(clock,u,v))
        job=model_recipes.grind_sign_recipe(exe)
        self.assertEqual(job['block'],model_recipes.recipes()['grind_signs.jgc']['block'])
        plan=self.work/'models.recipe';plan.write_bytes(job['block'])
        driver=self.work/'model-driver.c';driver.write_text(DRIVER)
        sources=('portable_models_jobs','portable_models_colors','portable_models_pack','portable_models','portable_disc','portable_convert','portable_indexed','portable_scratch')
        subprocess.run(['cc','-std=gnu99','-O2','-ffp-contract=off','-I'+str(ROOT/'psp/src'),str(driver),*[str(ROOT/'psp/src'/(n+'.c')) for n in sources],'-lm','-o',str(self.work/'models')],check=True)
        model=self.work/'grind_signs.jgc'
        subprocess.run([self.work/'models','convert',plan,path,self.work,model],check=True)
        mesh=model.read_bytes();h=struct.unpack_from('<4s16I',mesh)
        self.assertEqual((h[0],h[1],h[6],h[7]),(b'JGC3',36,50,32))
        for texture in range(h[6]):
            width,height=struct.unpack_from('<2H',mesh,h[13]+texture*16)
            self.assertLessEqual(max(width,height),512,(texture,width,height))
        # Shared atlas pages contain many small signs. Preserve page density.
        self.assertEqual(sum(max(struct.unpack_from("<2H",mesh,h[13]+i*16))==512 for i in range(h[6])),10)
        triangles=0
        counts={}
        for i,spec in enumerate(job['specs']):
            parts=spec.split(':');root,motion=(int(parts[j],16) for j in (6,7))
            b0,nb,m0,nm=struct.unpack_from('<4I',mesh,h[8]+i*48)
            self.assertEqual(bool(nm),bool(motion))
            if motion:
                frames=struct.unpack_from('<H',bank,motion-sr.SB+2)[0]
                self.assertEqual(struct.unpack_from('<I',mesh,h[14]+m0*8)[0],frames)
            expected=0
            for node,_ in sr.tree(s,root,sr.IDENTITY):
                if node['model'] and not node['ev']&8:
                    vl,pl=s.words(node['model'],2)
                    if pl:expected+=len(nl.parse_plist(s.image,pl-sr.EB))
            actual=0
            for bone in range(b0,b0+nb):
                first,count=struct.unpack_from('<2I',mesh,h[9]+48*bone+40)
                for batch in range(first,first+count):actual+=struct.unpack_from('<H',mesh,h[10]+16*batch+10)[0]//3
            self.assertEqual(actual,expected,(i,parts[0]));triangles+=actual;counts[parts[0]]=actual
        self.assertEqual(triangles,3228)
        for kind,faces in {12:110,17:34,32:76}.items():
            self.assertEqual(counts[f'sign{kind}_0'],faces)
            self.assertNotIn(f'sign{kind}_1',counts)
        catalog={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
        for file in (metadata,model):
            self.assertEqual(hashlib.sha256(file.read_bytes()).hexdigest(),catalog[file.name]['sha256'])
            self.assertEqual(file.stat().st_size,catalog[file.name]['bytes'])


if __name__=='__main__':unittest.main()
