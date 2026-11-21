"""Check the actual fan geometry and its independent, signed placement terms."""
from pathlib import Path
import os
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PROBE = r'''
#include "shadow_wall_sections.h"
#include <stdio.h>
#include <stdlib.h>

/* Include the implementation in this host probe so allocation failures can be
   injected, and partitions with an exact T-junction can be supplied directly. */
static unsigned calls,fail_call,live;
static void *test_malloc(size_t bytes)
{
    if(++calls==fail_call)return NULL;
    void *p=malloc(bytes);if(p)live++;return p;
}
static void *test_calloc(size_t n,size_t size)
{
    if(++calls==fail_call)return NULL;
    void *p=calloc(n,size);if(p)live++;return p;
}
static void *test_realloc(void *old,size_t bytes)
{
    if(++calls==fail_call)return NULL;
    int empty=old==NULL;void *p=realloc(old,bytes);if(p && empty)live++;
    return p;
}
static void test_free(void *p){if(p)live--;free(p);}
#define malloc test_malloc
#define calloc test_calloc
#define realloc test_realloc
#define free test_free
#include "shadow_wall_sections.c"
#undef malloc
#undef calloc
#undef realloc
#undef free

static int conforming_edges(void)
{
    /* Each of the three sides has two T-junctions. Every possible boundary
       anchor would skip a collinear segment, so the fan must start inside. */
    const Point ring[]={{0,0},{2,0},{4,0},{6,0},{4,2},{2,4},{0,6},{0,4},{0,2}};
    for(unsigned all_present=0;all_present<=1;all_present++){
        Cells c={test_calloc(10,sizeof *c.p),10,10};
        c.p[0]=polygon(9);
        for(unsigned i=0;i<9;i+=all_present ? 1:3)c.p[0]->p[c.p[0]->count++]=ring[i];
        for(unsigned i=0;i<9;i++){
            Point a=ring[i],b=ring[(i+1)%9];
            Polygon *q=c.p[i+1]=polygon(3);
            q->p[0]=b;q->p[1]=a;
            q->p[2]=(Point){(a.x+b.x+b.y-a.y)*.5,(a.y+b.y+a.x-b.x)*.5};q->count=3;
        }
        if(!conform_cells(&c))return 11;
        Polygon *center=c.p[0];
        if(center->count!=11 || memcmp(center->p+1,center->p+10,sizeof(Point)))return 12;
        for(unsigned i=0;i<9;i++){
            Point a=center->p[i+1],b=center->p[i+2];
            if(line(a,b,center->p[0])<=0)return 13;
            /* Coordinates are compared as bytes, as the two raster edges
               must project from exactly the same input vertices. */
            Polygon *neighbor=c.p[i+1];
            if(memcmp(&a,neighbor->p+1,sizeof(Point)) || memcmp(&b,neighbor->p,sizeof(Point)))return 14;
        }
        close_cells(&c);
    }
    return live ? 15:0;
}

typedef int (*Bake)(ShadowWallSections *,const Stage *,const LevelShadow *,const ShadowWallFace *,unsigned);
static int allocation_failures(Bake bake,const Stage *stage,const LevelShadow *bank,const ShadowWallFace *faces,unsigned n)
{
    unsigned allocation_count=calls; /* Calls used by the successful reference bake. */
    for(unsigned at=1;at<=allocation_count;at++){
        unsigned before=live;
        ShadowWallSections target={0};
        target.cells=test_malloc(sizeof *target.cells);target.cell_count=1;
        target.vertices=test_malloc(sizeof *target.vertices);target.vertex_count=1;
        target.terms=test_malloc(sizeof *target.terms);target.term_count=1;
        ShadowWallSections saved=target;
        calls=0;fail_call=at;
        int ok=bake(&target,stage,bank,faces,n);
        fail_call=0;
        if(!ok && memcmp(&saved,&target,sizeof saved))return 16;
        shadow_wall_sections_free(&target);
        if(live!=before)return 17;
    }
    return 0;
}
static void *read_file(const char *name)
{
    FILE *f=fopen(name,"rb");
    if(!f || fseek(f,0,SEEK_END))exit(2);
    long size=ftell(f);if(size<0 || fseek(f,0,SEEK_SET))exit(2);
    void *p=malloc((size_t)size);
    if(!p || fread(p,1,size,f)!=(size_t)size)exit(2);
    fclose(f);return p;
}
int main(int argc,char **argv)
{
    if(argc==2)return conforming_edges();
    if(argc<3 || argc>5)return 2;
    Bake bake=shadow_wall_sections_build;int check_allocations=0;
    for(int i=3;i<argc;i++){
        if(!strcmp(argv[i],"guard"))bake=shadow_wall_sections_build_guarded;
        if(!strcmp(argv[i],"allocations"))check_allocations=1;
    }
    Stage stage={0};stage.base=read_file(argv[1]);stage.h=(void *)stage.base;
    stage.obj=(void *)(stage.base+stage.h->off_obj);stage.batch=(void *)(stage.base+stage.h->off_batch);
    stage.vert=(void *)(stage.base+stage.h->off_vert);stage.idx=(void *)(stage.base+stage.h->off_idx);
    LevelShadow bank={0};bank.city_image=read_file(argv[2]);bank.city=(void *)bank.city_image;
    bank.models=(void *)(bank.city_image+bank.city->off_models);
    bank.placements=(void *)(bank.city_image+bank.city->off_placements);
    ShadowWallFace faces[8];unsigned count=0;
    while(count<8 && scanf("%hu%hu%hu",&faces[count].object,&faces[count].batch,&faces[count].face)==3)count++;
    ShadowWallSections result={0};
    if(!bake(&result,&stage,&bank,faces,count))return 3;
    if(check_allocations && allocation_failures(bake,&stage,&bank,faces,count))return 6;
    ShadowWallFace bad={65535,0,0};
    ShadowWallCell *saved=result.cells;
    if(bake(&result,&stage,&bank,&bad,1) || result.cells!=saved)return 4;
    for(unsigned i=0;i<result.cell_count;i++){
        const ShadowWallCell *cell=result.cells+i;
        printf("%u %u %u %u",cell->source.object,cell->source.batch,cell->source.face,cell->term_count);
        for(unsigned j=0;j<cell->term_count;j++){
            const ShadowWallTerm *t=result.terms+cell->first_term+j;printf(" %hu %hd",t->placement,t->winding);
        }
        for(unsigned j=0;j<cell->vertex_count;j++){
            const float *p=result.vertices[cell->first_vertex+j];printf(" %.9g %.9g %.9g",p[0],p[1],p[2]);
        }
        putchar('\n');
    }
    if(!bake(&result,&stage,&bank,NULL,0) || result.cell_count)return 5;
    shadow_wall_sections_free(&result);shadow_wall_sections_free(&result);
    free(bank.city_image);free(stage.base);return live ? 7:0;
}
'''


def receiver():
    positions = [(-7, -4, 0), (7, -4, 0), (0, 7, 0)]
    obj = struct.pack('<4f4I', 0, 0, 0, 10, 0, 1, 0, 0)
    batch = struct.pack('<2I4H', 0, 0, 3, 6, 0, 0)
    vertices = b''.join(struct.pack('<2fI3f', 0, 0, 0, *p) for p in positions)
    indices = struct.pack('<6H', 0, 1, 2, 0, 1, 1)
    head = struct.pack('<4s11I6f', b'JGS1', 0, 1, 1, 3, 6, 72, 72, 104,
                       120, 192, 204, -7, -4, 0, 7, 7, 0)
    return head + obj + batch + vertices + indices


def cubes(signs,translations=None):
    corners = [(-1,-1,-1), (1,-1,-1), (1,1,-1), (-1,1,-1),
               (-1,-1,1), (1,-1,1), (1,1,1), (-1,1,1)]
    quads = [(0,3,2,1), (4,5,6,7), (0,1,5,4), (2,3,7,6), (0,4,7,3), (1,2,6,5)]
    faces = [(q[0],q[j],q[j+1]) for q in quads for j in (1,2)]
    models, placements, payload = [], [], bytearray()
    offset = 48 + (32+56)*len(signs)
    for i, winding in enumerate(signs):
        start = offset+len(payload)
        payload.extend(struct.pack('<24f', *(v for p in corners for v in p)))
        indices = [v for f in faces for v in (f if winding > 0 else f[::-1])]
        models.append(struct.pack('<4I4f', start, 8, start+8*12, 36, 0, 0, 0, 2))
        payload.extend(struct.pack('<36H', *indices))
        x,y=translations[i] if translations is not None else (i,0)
        placements.append(struct.pack('<HHI12f', 0, i, i, 1,0,0,x, 0,1,0,y, 0,0,1,0))
    head = struct.pack('<4s7I4f', b'JSH1', 1, 1, len(signs), len(signs), 48, 48+32*len(signs),
                       offset+len(payload), 0,-1,0,1)
    return head+b''.join(models+placements)+payload


class ShadowWallSectionsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        src, cls.exe = cls.work/'probe.c', cls.work/'probe'
        src.write_text(PROBE)
        subprocess.run(['cc','-std=c99','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-Ipsp/src',src,'-lm','-o',cls.exe],
                       cwd=ROOT,check=True)

    def bake(self, stage, city, faces, check_allocations=False, guarded=False):
        command = [self.exe,stage,city] + (['allocations'] if check_allocations else [])
        if guarded:command.append('guard')
        run = subprocess.run(command,input=''.join('%d %d %d\n'%f for f in faces),
                             text=True,check=True,capture_output=True)
        cells=[]
        for line in run.stdout.splitlines():
            a=line.split(); n=int(a[3])
            terms={int(a[4+j*2]):int(a[5+j*2]) for j in range(n)}
            vertices=[tuple(map(float,a[j:j+3])) for j in range(4+2*n,len(a),3)]
            self.assertEqual(len(terms),n)
            self.assertGreaterEqual(len(vertices),3)
            cells.append((tuple(map(int,a[:3])),terms,vertices))
        return cells

    def test_shared_boundaries_have_identical_vertices(self):
        subprocess.run([self.exe,'edges'],check=True)

    def test_signed_overlapping_casters_and_empty_bank(self):
        stage,city=self.work/'receiver.jgs',self.work/'shadows.bin'
        stage.write_bytes(receiver())
        def terms_at(cells,x,y):
            matches=[]
            for face,terms,poly in cells:
                self.assertEqual(face,(0,0,0))
                if all((q[0]-p[0])*(y-p[1])-(q[1]-p[1])*(x-p[0])>=-1e-8
                       for p,q in zip(poly,poly[1:]+poly[:1])):
                    matches.append(terms)
            self.assertTrue(matches)
            self.assertTrue(all(v==matches[0] for v in matches))
            return matches[0]
        for signs in ([],[1,1],[1,-1]):
            with self.subTest(signs=signs):
                city.write_bytes(cubes(signs))
                cells=self.bake(stage,city,[(0,0,0),(0,0,1)],check_allocations=True)
                twice_area=sum(p[0]*q[1]-p[1]*q[0] for _,_,poly in cells
                               for p,q in zip(poly,poly[1:]+poly[:1]))
                self.assertAlmostEqual(twice_area,154,places=5)
                for point,ids in [((-2.7,-.31),[]),((-.4,.41),[0]),((.3,.26),[0,1]),((1.6,.41),[1])]:
                    self.assertEqual(terms_at(cells,*point),{i:signs[i] for i in ids if i<len(signs)})

    def test_guard_reclassifies_apron_and_preserves_uniform_receivers(self):
        stage,city=self.work/'apron.jgs',self.work/'apron-shadows.bin'
        stage.write_bytes(receiver())
        face=[(0,0,0)]
        city.write_bytes(cubes([-1],[(0,-5.5)]))
        self.assertEqual(self.bake(stage,city,face,guarded=True),self.bake(stage,city,face))

        # The first cube makes the source face partial. The second just misses
        # the original bounds, but casts a negative winding into its apron.
        city.write_bytes(cubes([1,-1],[(0,0),(0,-5.5)]))
        cells=self.bake(stage,city,face,check_allocations=True,guarded=True)
        for (x,y),expected in [((.1,-4.71),{1:-1}),((.1,-4.31),{}),((.1,-3.71),{}),
                               ((.1,.5),{0:1}),((.1,-5.1),None)]:
            matches=[]
            for _,terms,fan in cells:
                for j in range(2,len(fan)):
                    tri=(fan[0],fan[j-1],fan[j])
                    if all((b[0]-a[0])*(y-a[1])-(b[1]-a[1])*(x-a[0])>=0
                           for a,b in zip(tri,tri[1:]+tri[:1])):
                        matches.append(terms)
            self.assertEqual(matches,[expected] if expected is not None else [])

    def test_installed_shibuya_billboard_front(self):
        assets=os.getenv('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        d=Path(assets);faces=[(614,1661,0),(614,1661,1)]
        cells=self.bake(d/'stage1.jgs',d/'shadows1.bin',faces)
        self.assertEqual([row[0] for row in cells],faces)
        self.assertTrue(all(not terms and len(vertices)==3 for _,terms,vertices in cells))


if __name__=='__main__':
    unittest.main()
