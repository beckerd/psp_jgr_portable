"""Independent disc/AFS/Ninja inspection of the native shadow outputs.

Uses the Python disc reader and direct struct decoding, not native model
walking or native output checksums as the geometry oracle.
"""
from pathlib import Path
import math
import os
import struct
import unittest
from disc import Disc
from test_misc import Misc

class ShadowAssets(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        gdi=os.environ.get('JGR_TEST_GDI')
        if not gdi:raise unittest.SkipTest('Set JGR_TEST_GDI to the supported original disc')
        cls.gdi=gdi;cls.disc=Disc(Path(gdi));cls.disc.identify();Misc.setUpClass()
        cls.exe=cls.file('1ST_READ.BIN');cls.work=Misc.work
    @classmethod
    def tearDownClass(cls):cls.disc.close();Misc.tearDownClass()
    @classmethod
    def file(cls,name,index=None):
        e=cls.disc.entry(name)
        if index is None:return cls.disc.extent(e.lba,e.size)
        header=cls.disc.extent(e.lba,8+(index+1)*8);assert header[:4]==b'AFS\0'
        off,size=struct.unpack_from('<2I',header,8+index*8);skip=off%2048
        return cls.disc.extent(e.lba+off//2048,skip+size)[skip:]
    def convert(self,name):
        out=self.work/name
        self.assertEqual(Misc.lib.convert(os.fsencode(self.gdi),name.encode(),os.fsencode(out)),0)
        return out.read_bytes()
    def test_city_source_meshes_and_placements(self):
        tables={1:(63,34,0x8c106288,0x8c1076bc),2:(114,60,0x8c10844c,0x8c10a450),5:(71,26,0x8c20317c,0x8c2040d4)}
        for stage,(sectors,models,table,roots) in tables.items():
            with self.subTest(stage=stage):
                source=self.file(f'JETRADIO/STAGE{stage}.AFS',0);out=self.convert(f'shadows{stage}.bin')
                def read(address,fmt):
                    bank,base=(source,0x8cb00000) if address>=0x8cb00000 else (self.exe,0x8c010000)
                    return struct.unpack_from('<'+fmt,bank,address-base)
                header=struct.unpack_from('<4s7I4f',out);self.assertEqual(header[1:4],(stage,sectors,models))
                for i in range(models):
                    root=read(roots+i*4,'I')[0];ev,mesh=read(root,'2I');child,sibling=read(root+44,'2I')
                    # These original banks use one identity node per volume.
                    self.assertEqual((ev&7,child,sibling),(7,0,0))
                    vl,pl=read(mesh,'2I');kind,size,first,nv=read(vl,'4H');pk,ps,nt=read(pl,'3H')
                    self.assertEqual((kind,first,pk),(34,0,56))
                    vo,onv,io,ni,*_=struct.unpack_from('<4I4f',out,48+i*32)
                    self.assertEqual((onv,ni),(nv,nt*3))
                    self.assertEqual(out[vo:vo+nv*12],source[vl+8-0x8cb00000:vl+8-0x8cb00000+nv*12])
                    expected=[read(pl+6+j*6,'3H') for j in range(nt)]
                    actual=[struct.unpack_from('<3H',out,io+j*6) for j in range(nt)]
                    # PSP may reverse an inside-out mesh for signed z-fail.
                    reverse=[(a,c,b) for a,b,c in expected]
                    self.assertTrue(actual==expected or actual==reverse)
                    self.assertEqual(read(vl+4+size*4,'H')[0],255)
                    self.assertEqual(read(pl+4+ps*2,'H')[0],255)
                placements=[]
                for sector in range(sectors):
                    at=read(table+sector*4,'I')[0]
                    if not at:continue
                    for _ in range(4096):
                        model=read(at,'i')[0]
                        if model<=-2:break
                        if model>=0:placements.append((sector,model,at))
                        at+=40
                    else:self.fail('unterminated source placement list')
                self.assertEqual(len(placements),header[4])
                for i,expected in enumerate(placements):
                    row=struct.unpack_from('<HHI12f',out,header[6]+i*56);self.assertEqual(row[:3],expected)
                    pos=read(expected[2]+4,'3f');angles=read(expected[2]+16,'3i')
                    self.assertEqual((row[6],row[10],row[14]),pos)
                    sx,sy,sz=[math.sin((v&65535)*math.tau/65536) for v in angles]
                    cx,cy,cz=[math.cos((v&65535)*math.tau/65536) for v in angles]
                    rotation=(cz*cy,cz*sy*sx-sz*cx,cz*sy*cx+sz*sx,sz*cy,sz*sy*sx+cz*cx,sz*sy*cx-cz*sx,-sy,cy*sx,cy*cx)
                    actual=tuple(row[3+r*4+c] for r in range(3) for c in range(3))
                    for a,b in zip(actual,rotation):self.assertAlmostEqual(a,b,places=5)
    def test_all_original_player_proxy_trees(self):
        out=self.convert('playershadows.bin');_,nodes,nv,ni,on,ov,oi,size=struct.unpack_from('<4s7I',out)
        self.assertEqual(size,len(out));seen=0
        for slot in range(16):
            data=self.file('JETRADIO/PLAYER.AFS',slot*2+(2 if slot>=8 else 0));self.assertEqual(data[:4],b'PLAY')
            end=struct.unpack_from('<I',data,8)[0]
            roots=[struct.unpack_from('<I',data,a+4)[0] for a in range(12,end,8) if struct.unpack_from('<I',data,a)[0]==1]
            tree=[]
            def walk(at,parent=-1):
                while at:
                    own=len(tree);tree.append((at,parent));child,sibling=struct.unpack_from('<2I',data,at+44)
                    walk(child,own);at=sibling
            walk(roots[4]);first,count=struct.unpack_from('<2I',out,32+slot*8);self.assertEqual((first,count),(seen,len(tree)));seen+=count
            for j,(at,parent) in enumerate(tree):
                ev,mesh=struct.unpack_from('<2I',data,at);row=on+(first+j)*60
                self.assertEqual(struct.unpack_from('<hH',out,row),(parent,ev))
                self.assertEqual(out[row+4:row+40],data[at+8:at+44])
                v0,nverts,i0,words,strips=struct.unpack_from('<5I',out,row+40)
                if not mesh:self.assertEqual((nverts,words,strips),(0,0,0));continue
                vl,pl=struct.unpack_from('<2I',data,mesh);kind,_,vfirst,source_nv=struct.unpack_from('<4H',data,vl)
                self.assertEqual((kind,vfirst,source_nv),(34,0,nverts))
                self.assertEqual(out[ov+v0*12:ov+(v0+nverts)*12],data[vl+8:vl+8+nverts*12])
                pk,_,source_strips=struct.unpack_from('<3H',data,pl);self.assertEqual((pk,source_strips),(58,strips))
                self.assertEqual(out[oi+i0*2:oi+(i0+words)*2],data[pl+6:pl+6+words*2])
        self.assertEqual(seen,nodes)

if __name__=='__main__':unittest.main()
