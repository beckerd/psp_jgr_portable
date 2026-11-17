import os
import struct
import unittest
from pathlib import Path
from grind_sign_optimize import optimize, planar_indices, H, S, D, V

class GrindFarSigns(unittest.TestCase):
    def test_planar_boundary_uv_and_animation_ownership(self):
        # Subdivided rectangle with one collinear boundary point.
        v=[(x/2,y/2,0xff808080,x,y,0) for x,y in [(0,0),(1,0),(2,0),(2,2),(0,2)]]
        ix=[0,1,4,1,3,4,1,2,3]
        out=planar_indices(v,ix,{},(256,256))
        self.assertEqual(len(out),6)
        self.assertEqual(set(out),{0,2,3,4})
        self.assertEqual(out,planar_indices(v,ix,{i:7 for i in range(5)},(256,256)))
        self.assertEqual(ix,planar_indices(v,ix,{1:7},(256,256)))
        changed=v.copy();changed[1]=(0.9,*v[1][1:])
        self.assertEqual(ix,planar_indices(changed,ix,{},(256,256)))
        changed=v.copy();changed[1]=(*v[1][:-1],1)
        self.assertEqual(ix,planar_indices(changed,ix,{},(256,256)))

    def test_hole_and_overlay_order_are_retained(self):
        v=[(x,y,0xffffffff,x,y,0) for x,y in [(0,0),(3,0),(3,3),(0,3),(1,1),(2,1),(2,2),(1,2)]]
        ix=[0,1,4,1,5,4,1,2,5,2,6,5,2,3,6,3,7,6,3,0,7,0,4,7]
        self.assertEqual(ix,planar_indices(v,ix,{},(256,256)))

    def test_prepared_bank_preserves_near_models_and_animation(self):
        assets=os.environ.get('JGR_TEST_ASSETS');cache=os.environ.get('JGR_TEST_GRIND_GSP')
        if not assets or not cache:self.skipTest('Set assets and the original prepared GSP')
        original=Path(cache).read_bytes();jgc=(Path(assets)/'grind_signs.jgc').read_bytes()
        fresh,report=optimize(original,jgc);a,b=H.unpack_from(original),H.unpack_from(fresh)
        for section,count,stride in [(14,7,8),(15,8,24),(17,10,40),(18,11,4)]:
            self.assertEqual(a[count],b[count]);self.assertEqual(original[a[section]:a[section]+a[count]*stride],fresh[b[section]:b[section]+b[count]*stride])
        self.assertLess(b[6],a[6]);self.assertLess(b[9],a[9]);self.assertEqual(a[3],b[3])
        for i in range(a[5]):
            old=S.unpack_from(original,a[12]+i*S.size);new=S.unpack_from(fresh,b[12]+i*S.size)
            self.assertEqual(old[0],new[0]);self.assertEqual(old[4:],new[4:])
            if old[0]==0xffffffff:continue
            def stream(data,h,slot,pass_id):
                result=[]
                for di in range(slot[1+pass_id],slot[2+pass_id]):
                    d=D.unpack_from(data,h[13]+di*D.size)
                    ix=struct.unpack_from('<%dH'%d[3],data,h[16]+d[1]*2)
                    result.append((d[4:6],tuple(V.unpack_from(data,h[15]+(d[0]+k)*24) for k in ix)))
                return result
            if not i&1:
                for p in range(2):self.assertEqual(stream(original,a,old,p),stream(fresh,b,new,p))
            else:
                # Alpha draw/material ordering is never consolidated.
                self.assertEqual([r[0] for r in stream(original,a,old,1)],[r[0] for r in stream(fresh,b,new,1)])
        self.assertTrue(all(r['triangles_after']<=r['triangles_before'] for r in report))

if __name__=='__main__':unittest.main()
