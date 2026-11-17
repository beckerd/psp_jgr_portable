"""Far-window images change only distant texture bindings, never geometry."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
UNIT = r'''
#include <assert.h>
#include "portable_stage.c"
typedef struct {float u,v;uint32_t color;float p[3];} GrindCityVertex;
static void run(void) {
 Stage s={0};s.stage=6;s.final_city=1;s.textures=130;s.ntex=130;
 s.objects=3;s.batches=3;s.vertices=12;s.indices=18;
 s.exe.size=0xf54c0;s.code=calloc(1,s.exe.size);encode(s.code+0x8c0f54bc-EB,0x400);
 s.remap=malloc((MAX_TEX+1)*2);memset(s.remap,255,(MAX_TEX+1)*2);
 s.tex=calloc(MAX_TEX+1,sizeof *s.tex);s.used=calloc(MAX_TEX+1,1);
 for(unsigned i=0;i<130;i++)s.remap[i]=i;
 for(unsigned i=0;i<7;i++)s.sections[i]=tmpfile();
 unsigned char rgba[16*16*4];
 for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++) {
  unsigned at=4*(y*16+x);rgba[at]=40+x*8;rgba[at+1]=60+y*8;rgba[at+2]=120;rgba[at+3]=255;
 }
 assert(!jgr_indexed_texture(rgba,16,16,16,16,s.sections[5],s.tex+21));
 for(unsigned i=0;i<256;i++){rgba[4*i]=20;rgba[4*i+1]=40;rgba[4*i+2]=60;rgba[4*i+3]=(i%16<3)?255:0;}
 assert(!jgr_indexed_texture(rgba,16,16,16,16,s.sections[5],s.tex+40));
 unsigned char objects[96]={0};
 for(unsigned i=0;i<3;i++) {unsigned char *o=objects+32*i;real(o+12,200);encode(o+16,i);encode(o+20,1);encode(o+24,i?2:0);encode(o+28,i?1:0);}
 GrindCityBatch batches[3]={{0,0,4,6,21,0},{4,6,4,6,21,0},{8,12,4,6,40,1}};
 unsigned short indices[18]={0,1,2,0,2,3,0,1,2,0,2,3,0,1,2,0,2,3};
 GrindCityVertex v[12];
 for(unsigned i=0;i<12;i++) {
  unsigned j=i%4;float x=(j==1||j==2)?100:0,y=j>=2?100:0;
  v[i]=(GrindCityVertex){x/100,y/100,0xffa0a0a0,{x,y,i>=8?.5f:0}};
 }
 assert(fwrite(objects,1,sizeof objects,s.sections[0])==sizeof objects);
 assert(fwrite(batches,1,sizeof batches,s.sections[1])==sizeof batches);
 assert(fwrite(v,1,sizeof v,s.sections[2])==sizeof v);
 assert(fwrite(indices,1,sizeof indices,s.sections[3])==sizeof indices);
 assert(!grind_city_prepare(&s));
 GrindCityBatch after[3];GrindCityVertex av[12];unsigned short ai[18];
 assert(!grind_city_read(s.sections[1],after,sizeof after));assert(!grind_city_read(s.sections[2],av,sizeof av));assert(!grind_city_read(s.sections[3],ai,sizeof ai));
 assert(!memcmp(after,batches,sizeof batches[0]));assert(!memcmp(av,v,sizeof v[0]*4));assert(!memcmp(ai,indices,12));
 assert(after[2].flags==batches[2].flags && after[2].texture==40);
 assert(after[1].indices==6 && after[1].texture>130);
 assert(s.tex[s.remap[after[1].texture]].width==32 && s.textures==131);
 assert(!memcmp(av,v,sizeof v));assert(!memcmp(ai,indices,sizeof indices));
 for(unsigned i=0;i<7;i++)fclose(s.sections[i]);
 free(s.code);free(s.remap);free(s.tex);free(s.used);
}
int main(void){run();puts("Grind far-only binding and geometry preservation checks passed");return 0;}
'''


def city(path):
    data = path.read_bytes()
    h = struct.unpack_from('<4s11I', data)
    objects = [struct.unpack_from('<4f4I', data, h[7]+32*i) for i in range(h[2])]
    batches = [struct.unpack_from('<2I4H', data, h[8]+16*i) for i in range(h[3])]
    def triangles(i):
        vo, io, nv, ni, _, _ = batches[i]
        indices = struct.unpack_from('<'+'H'*ni, data, h[10]+io*2)
        return [data[h[9]+(vo+j)*24:h[9]+(vo+j+1)*24] for j in indices]
    return data, h, objects, batches, triangles


class GrindCityTests(unittest.TestCase):
    def test_far_only_bindings_leave_geometry_and_layers_intact(self):
        with tempfile.TemporaryDirectory(prefix='jgr-grind-city-') as tmp:
            p = Path(tmp); (p/'test.c').write_text(UNIT)
            names = ('portable_stage_pack', 'portable_scratch', 'portable_models', 'portable_disc', 'portable_convert', 'portable_indexed')
            subprocess.run(['cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Ipsp/src', str(p/'test.c'),
                            *[f'psp/src/{n}.c' for n in names], '-lm', '-o', str(p/'test')], cwd=ROOT, check=True)
            subprocess.run([p/'test'], check=True)

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_BEFORE_ASSETS'), 'Before/after assets required')
    def test_near_art_and_geometry_and_far_triangle_budget(self):
        old = city(Path(os.environ['JGR_TEST_BEFORE_ASSETS'])/'stage6.jgs')
        new = city(Path(os.environ['JGR_TEST_ASSETS'])/'stage6.jgs')
        a, ha, oa, ba, ta = old; b, hb, ob, bb, tb = new
        self.assertEqual(ha[1], 130); self.assertEqual(hb[1], 133)
        self.assertEqual(ha[2:4], hb[2:4])
        for i in range(130):
            x = struct.unpack_from('<4H2I', a, ha[6]+16*i)
            y = struct.unpack_from('<4H2I', b, hb[6]+16*i)
            self.assertEqual(x[:4], y[:4]); n = x[0]*x[1]
            self.assertEqual(a[x[4]:x[4]+1024+n], b[y[4]:y[4]+1024+n])
        far_batches = {i for o in oa if o[6]&2 for i in range(o[4], o[4]+o[5])}
        self.assertEqual(oa, ob)
        corrections = rebound = 0
        for i, (x, y) in enumerate(zip(ba, bb)):
            self.assertEqual(x[:4], y[:4]); self.assertEqual(ta(i), tb(i))
            self.assertIn(y[5], (x[5], x[5]&~1))
            corrections += bool(x[5]&1 and not y[5]&1)
            if i in far_batches and x[3] and x[4] in (21, 22, 23):
                self.assertEqual(y[4], 130+x[4]-21); rebound += 1
            else: self.assertEqual(x[4], y[4])
        self.assertEqual(corrections, 148); self.assertGreater(rebound, 140)
        # Sector memberships, near/far thresholds, and ownership stay exact.
        ar = (Path(os.environ['JGR_TEST_BEFORE_ASSETS'])/'stage6.jrs').read_bytes()
        br = (Path(os.environ['JGR_TEST_ASSETS'])/'stage6.jrs').read_bytes()
        self.assertEqual(ar[:28], br[:28]); self.assertEqual(ar[32:], br[32:])


if __name__ == '__main__': unittest.main()
