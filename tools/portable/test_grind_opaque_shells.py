import struct
import sys
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))

from grind_opaque_shells import VERTEX, simplify_indices, simplify_opaque_shells


def vertex(x,y,z=0, colour=0xff636363, u=None):
    return VERTEX.pack(x if u is None else u,y,colour,x,y,z)


def covered(points, indices, x, y):
    for i in range(0,len(indices),3):
        a,b,c=(np.array(points[j][:2]) for j in indices[i:i+3])
        cross=lambda u,v:u[0]*v[1]-u[1]*v[0]
        if min(cross(b-a,[x-a[0],y-a[1]]),cross(c-b,[x-b[0],y-b[1]]),
               cross(a-c,[x-c[0],y-c[1]]))>=-1.e-8:
            return True
    return False


class ShellTest(unittest.TestCase):
    def test_straight_wall_reduces_to_two_with_same_coverage(self):
        points=[(0,0),(1,0),(2,0),(2,1),(0,1)]
        packed=b''.join(vertex(*p) for p in points)
        old=(1,2,3,1,3,4,1,4,0)
        new=simplify_indices(packed,old,True)
        self.assertEqual(len(new),6)
        for x in np.linspace(-.2,2.2,18):
            for y in np.linspace(-.3,1.3,17):
                self.assertEqual(covered(points,new,x,y),covered(points,old,x,y))

    def test_bent_panel_inset_and_lighting_seam_are_kept(self):
        old=(1,2,3,1,3,4,1,4,0)
        for middle in [vertex(1,0,.3),vertex(1,.4),vertex(1,0,colour=0xff29af17),vertex(1,0,u=.3)]:
            packed=vertex(0,0)+middle+vertex(2,0)+vertex(2,1)+vertex(0,1)
            self.assertEqual(simplify_indices(packed,old,True),old)

    def test_collinear_vertex_shared_with_another_paint_region_stays_welded(self):
        points=[(0,0),(0,1),(-1,1),(-1,-1),(0,-1),(0,0),(1,-1)]
        packed=b''.join(vertex(*p,colour=0xff636363 if i<5 else 0xffaaccee)
                        for i,p in enumerate(points))
        old=(0,1,2,0,2,3,0,3,4,5,4,6)
        self.assertEqual(simplify_indices(packed,old,False),old)

    def test_last_equal_depth_copy_wins_both_sidedness_modes(self):
        packed=b''.join(vertex(x,y,colour=c) for c in (0xff121212,0xffdeadde) for x,y in [(0,0),(1,0),(0,1)])
        new=simplify_indices(packed,(0,1,2,5,3,4),False)
        self.assertEqual(new,(5,3,4))
        reversed_pair=(0,1,2,4,3,5)
        self.assertEqual(simplify_indices(packed,reversed_pair,False),reversed_pair)

    def test_interior_fan_preserves_winding_and_hole_coverage(self):
        points=[(0,0),(3,0),(3,3),(0,3),(1.5,1.5)]
        packed=b''.join(vertex(*p) for p in points)
        old=(4,0,1,4,1,2,4,2,3,4,3,0)
        self.assertEqual(len(simplify_indices(packed,old,True)),6)
        # The missing wedge is an opening, with no straight wall boundary
        # through the center. Choosing a diagonal across it adds coverage.
        wedge=(4,0,1,4,1,2,4,2,3)
        self.assertEqual(simplify_indices(packed,wedge,True),wedge)

    def test_only_unshared_opaque_far_building_batches_change(self):
        objects=[[0,0,0,1,0,2,2,1],[0,0,0,1,1,1,0,1],[0,0,0,1,2,1,2,83],
                 [0,0,0,1,3,1,2,2],[0,0,0,1,4,1,0,1]]
        v=vertex(0,0)+vertex(1,0)+vertex(0,1)
        orig=struct.pack('<6H',0,1,2,0,1,2)
        indices=bytearray(orig)
        batches=[[0,0,3,6,1,0] for _ in range(5)];batches[3][5]=1
        result=simplify_opaque_shells(objects,batches,v,indices)
        self.assertEqual(result['triangles_removed'],1)
        self.assertEqual([b[3] for b in batches],[3,6,6,6,6])
        self.assertEqual(indices[:len(orig)],orig)


if __name__=='__main__':
    unittest.main()
