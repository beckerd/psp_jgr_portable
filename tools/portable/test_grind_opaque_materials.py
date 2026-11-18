import struct
import sys
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from grind_opaque_materials import VERTEX, bake_building_materials, mip_chain, shade_triangles
from grind_window_shading import triangle_samples


def wall(color=0x80ff8040):
    return [(u,v,color,x,y,0) for u,v,x,y in [(0,0,0,10),(1,0,10,10),(0,1,0,20)]]


class OpaqueBuildingsTests(unittest.TestCase):
    def test_color_groups_retain_independent_light_and_alpha(self):
        rows=wall()
        vertices=bytearray().join(VERTEX.pack(*v) for v in rows)
        indices=bytearray(struct.pack('<3H',0,1,2))
        batches=[[0,0,3,3,0,0],[0,0,3,3,1,1],[0,0,3,3,2,0]]
        # The near placement borrows the first batch's vertices and indices.
        batches.append([0,0,3,3,0,0])
        objects=[[0,0,0,5,0,3,2,17],[0,0,0,5,3,1,0,17]]
        mats=[np.full((16,16,4),rgba,float) for rgba in
              ([255,128,64,255],[90,20,10,60],[0,255,255,255])]
        old_vertices=bytes(vertices)
        change=bake_building_materials(objects,batches,vertices,indices,mats)
        self.assertEqual(change['groups'][0]['slots'],[0,2])
        self.assertEqual(batches[1],[0,0,3,3,1,1])
        self.assertEqual(batches[3],[0,0,3,3,0,0])
        self.assertEqual(bytes(vertices[:len(old_vertices)]),old_vertices)
        vo,io,nv,ni,_,flags=batches[0]
        self.assertEqual((ni,flags,batches[2][3]),(6,4,0))
        ix=struct.unpack_from('<6H',indices,2*io)
        out=[VERTEX.unpack_from(vertices,24*(vo+i)) for i in ix]
        for i,row in enumerate(out):
            self.assertEqual(row[3:],rows[i%3][3:])
            self.assertEqual(row[2],0x80404040 if i<3 else 0x80ff8000)

    def test_repeated_facade_does_not_alias_to_one_row_of_windows(self):
        image=np.zeros((64,64,4));image[::2,:,:3]=240
        rows=[(u*128,v*128,0xffffffff,*pos) for u,v,col,*pos in wall()]
        output=shade_triangles(rows,np.array([[0,1,2]]),mip_chain(image),triangle_samples(12,1/3))
        self.assertEqual([VERTEX.unpack(v)[2] for v in output],[0xff787878]*3)

    def test_shared_batch_and_street_details_keep_their_texture(self):
        vertices=bytearray().join(VERTEX.pack(*v) for v in wall())
        indices=bytearray(struct.pack('<3H',0,1,2))
        batch=[0,0,3,3,0,0]
        for owners in (([0,0,0,1,0,1,2,83],),([0,0,0,1,0,1,2,17],[0,0,0,1,0,1,0,17])):
            batches=[list(batch)]
            result=bake_building_materials(owners,batches,vertices,indices,[])
            self.assertFalse(result['groups'])
            self.assertEqual(batches,[batch])


if __name__=='__main__':
    unittest.main()
