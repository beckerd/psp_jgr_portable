"""Setup-time distant geometry bounds and source asset preservation."""
import os
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]

class FarDetailTests(unittest.TestCase):
    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Original disc required')
    def test_grind_city_generated_from_disc_matches_prepared_identity(self):
        from tools.portable.test_stage_convert import Stage
        Stage.setUpClass()
        try:
            geometry=Stage.work/'stage6.jgs';ownership=Stage.work/'stage6.jrs'
            self.assertEqual(Stage.lib.city(os.fsencode(os.environ['JGR_TEST_GDI']),6,
                             os.fsencode(Stage.work),os.fsencode(geometry),os.fsencode(ownership)),0)
            rows={r['path']:r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
            for p in (geometry,ownership):
                data=p.read_bytes();self.assertEqual(len(data),rows[p.name]['bytes'])
                self.assertEqual(hashlib.sha256(data).hexdigest(),rows[p.name]['sha256'])
        finally:Stage.tearDownClass()

    def test_endpoint_bound_winding_seams_bones_and_thin_supports(self):
        with tempfile.TemporaryDirectory(prefix='jgr-far-detail-') as tmp:
            exe=Path(tmp)/'test'
            subprocess.run(['cc','-std=gnu99','-O1','-g','-Wall','-Wextra','-Werror',
                            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                            '-Ipsp/src','psp/tests/far_detail.c','-lm','-o',str(exe)],cwd=ROOT,check=True)
            subprocess.run([exe],check=True)

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_BEFORE_ASSETS'), 'Before/after prepared assets required')
    def test_near_city_geometry_and_lift_animation_preserved(self):
        old=Path(os.environ['JGR_TEST_BEFORE_ASSETS']);new=Path(os.environ['JGR_TEST_ASSETS'])
        def city(folder):
            b=(folder/'stage6.jgs').read_bytes();h=struct.unpack_from('<4s11I',b)
            r=(folder/'stage6.jrs').read_bytes();rh=struct.unpack_from('<4s7I',r);near=rh[4]
            payload=[]
            for i in range(near):
                obj=struct.unpack_from('<4f4I',b,h[7]+i*32);groups=[]
                for k in range(obj[4],obj[4]+obj[5]):
                    vo,io,nv,ni,t,f=struct.unpack_from('<II4H',b,h[8]+k*16)
                    groups.append((nv,ni,t,f,b[h[9]+vo*24:h[9]+(vo+nv)*24],b[h[10]+io*2:h[10]+(io+ni)*2]))
                payload.append((obj[:4],groups))
            textures=[]
            for i in range(130):
                width,height,flags,_,palette,pixels=struct.unpack_from('<4H2I',b,h[6]+i*16)
                textures.append((width,height,flags,b[palette:palette+1024],b[pixels:pixels+width*height]))
            return payload,textures,r,rh
        a,ta,ra,ha=city(old);b,tb,rb,hb=city(new);self.assertEqual(a,b);self.assertEqual(ta,tb)
        self.assertEqual(ha[1:4],hb[1:4])
        for i in range(ha[3]): # placement, sector, visibility rule, LOD distance, original source identity
            start=32+ha[2]*16+i*32;self.assertEqual(ra[start+8:start+32],rb[start+8:start+32])
        def lift(folder):
            b=(folder/'grind_lifts.jgc').read_bytes();h=struct.unpack_from('<4s16I',b);bones=[];groups=[]
            for i in range(h[2]):
                at=h[9]+i*48;bones.append(b[at:at+40]);first,count=struct.unpack_from('<2I',b,at+40)
                for k in range(first,first+count):
                    vo,io,nv,ni,t,f=struct.unpack_from('<II4H',b,h[10]+k*16)
                    if i<6:groups.append((nv,ni,t,f,b[h[11]+vo*40:h[11]+(vo+nv)*40],b[h[12]+io*2:h[12]+(io+ni)*2]))
            # Channel offsets are absolute; normalize them before comparing keys.
            motions=[]
            for i in range(h[7]):
                nf,ch=struct.unpack_from('<2I',b,h[14]+i*8);channels=[]
                # This bank has six bones in each of its two model rows.
                for j in range(6):
                    counts=struct.unpack_from('<6I',b,ch+j*24);tracks=[]
                    for n,off,stride in zip(counts[::2],counts[1::2],(12,6,12)):
                        tracks.append(b[h[15]+off:h[15]+off+n*stride])
                    channels.append(tracks)
                motions.append((nf,channels))
            return bones,groups,b[h[16]:],motions
        self.assertEqual(lift(old),lift(new))

if __name__=='__main__':unittest.main()
