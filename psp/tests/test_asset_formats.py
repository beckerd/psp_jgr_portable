"""Exercise the production loaders with current and unsupported asset formats."""
import ctypes as C
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def section(name, start, end):
    source = (ROOT / 'psp/src' / name).read_text()
    return source[source.index(start):source.index(end, source.index(start))]


class AssetFormats(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix='jgr-format-test-')
        path = Path(cls.build.name)
        # Compile the actual loader bodies and ABI headers. Only platform IO,
        # rendering fences and progress callbacks are supplied by the harness.
        code = '''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <malloc.h>
#include <pspkernel.h>
#include "graffiti.h"
#include "npc.h"
#include "font.h"
#include "font_source.h"
#include <pspgu.h>
typedef struct {float u,v;unsigned color;float x,y,z;} FV;
static float font_vertices[4096];static unsigned font_count;
static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices){
    const FV *v=vertices;(void)primitive;(void)format;(void)indices;
    for(int i=0;i<count;i++){
        font_vertices[font_count++]=v[i].x;font_vertices[font_count++]=v[i].y;
        font_vertices[font_count++]=v[i].u/gu.texwidth;font_vertices[font_count++]=v[i].v/gu.texheight;
    }
}
#define ge_submit_aux sceGuDrawArray
void font_draw(float x,float y,int scale,unsigned color,const char *s){}
void gfx_wait_idle(void){}
void asset_progress(void){}
void sceKernelDcacheWritebackAll(void){}
static void stage_prepared_forget(void){}
static void stage_capture_forget(void){}
static void stage_frustum_forget(void){}
static void stage_chain_forget(void){}
'''
        code += section('canplay.c', 'void graffiti_can_drops_free', 'int graffiti_can_drop')
        code += section('canplay.c', 'int graffiti_load_cans', 'int graffiti_cans_select')
        code += section('graffiti.c', 'static int finite_words', 'void graffiti_free')
        code += section('font.c', 'static unsigned char *g_font', 'static void font_bind')
        font_source=(ROOT/'psp/src/font.c').read_text()
        code += font_source[font_source.index('static void font_bind'):]
        code += section('npc.c', 'static int person_model', '/* people*.jgc')
        code += section('npc.c', 'int npcs_load(', '/* Rival / police squads')
        code += section('stage_instances.inc', 'static void stage_instance_point', 'static int stage_bind_instances')
        code += section('stage_grind_address.inc', '#include "grind_city_address.h"', 'typedef struct {')
        code += section('stage_visibility.inc', '#ifndef STAGE_ACTIVE_OCCLUDERS', 'static float visibility_dot')
        code += '''
int check_cans(const char *path){
    Graffiti g={0};int error=graffiti_load_cans(&g,path);
    free(g.cans);free(g.souls);return error;
}
int check_spots(const char *path){
    Graffiti g;int error=graffiti_load(&g,path,NULL);free_spots(&g);return error;
}
int check_peds(const char *path){
    Npcs s;int error=npcs_load(&s,path,NULL,1,1);free(s.p);return error;
}
int check_font(const char *path){return font_real_load(path);}
int check_wide_font(const char *path){return font_real_load_wide(path);}
int check_cached_caption_symbols(const unsigned char *rows){
    return g_symbol_row_ready && !memcmp(g_font+(FONT_SYMBOL_CACHE_Y-1)*256,rows,26*256);
}
unsigned trace_font(const char *text,float *vertices){
    font_count=0;gu_used=0;font_real_draw_xy(7,13,.75f,.625f,0xffffffff,text);
    memcpy(vertices,font_vertices,font_count*sizeof(float));return font_count;
}
int check_visibility(const char *path){
    unsigned char base=0;JgsHeader h={.n_obj=1};JgsObj object={0};
    Stage s={.base=&base,.h=&h,.obj=&object};return stage_visibility_load(&s,path);
}
'''
        source = path / 'formats.c'; source.write_text(code)
        library = path / 'formats.so'
        subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-std=gnu99',
                        '-Werror=implicit-function-declaration', '-DJGR_PORTABLE_ASSETS=1', '-Ipsp/src',
                        '-Ipsp/tests/stubs', '-Ipsp/tests/render_stubs',
                        str(source), '-lm', '-o', str(library)], cwd=ROOT, check=True)
        cls.lib = C.CDLL(str(library))
        for name in ('cans', 'spots', 'peds', 'font', 'wide_font', 'visibility'):
            getattr(cls.lib, 'check_' + name).argtypes = [C.c_char_p]
        cls.lib.trace_font.argtypes=[C.c_char_p,C.POINTER(C.c_float)]
        cls.lib.trace_font.restype=C.c_uint

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def check(self, name, data):
        path = Path(self.build.name) / 'fixture.bin'; path.write_bytes(data)
        return getattr(self.lib, 'check_' + name)(os.fsencode(path))

    def test_current_formats_load_and_previous_formats_are_rejected(self):
        cans = struct.pack('<4sIIIIIfffI', b'CAN3', 1, 1, 0, 0, 0, 1., 2., 3., 3)
        spots = (struct.pack('<4sI', b'SPT6', 1) + struct.pack('<II40f', 0, 0, 1., *([0.] * 39)) +
                 struct.pack('<II', 0, 0) + bytes(88))
        peds = struct.pack('<4sIIIIIffI3f', b'PED3', 1, 0, 1, 0, 0, 0., 1., 0, 1., 2., 3.)
        font = struct.pack('<4sIIIII', b'FNT2', 512, 512, 12, 24, 42) + bytes(64 + 512 * 256)
        wide = struct.pack('<4sIIIII', b'FNT2', 512, 512, 24, 24, 21) + bytes(64 + 512 * 256)
        visibility = (struct.pack('<4sIIIiiIII', b'JVO5', 1, 0, 2166136261, 0, 0, 1, 1, 1) +
                      bytes(24) + b'\xff' * 128 + struct.pack('<4fHHH', 0., 0., 0., 0., 0, 1, 0))
        for name, data, previous in (
                ('cans', cans, (b'CAN1', b'CAN2')),
                ('spots', spots, tuple(('SPT' + str(i)).encode() for i in range(1, 6))),
                ('peds', peds, (b'PED1', b'PED2')),
                ('font', font, (b'FNT1',)), ('wide_font', wide, (b'FNT1',)),
                ('visibility', visibility, (b'JVO4',))):
            with self.subTest(loader=name):
                self.assertEqual(self.check(name, data), 0)
                for magic in previous:
                    # CAN2 allowed only paint, so use a paint record when
                    # checking its rejection independently of the kind limit.
                    body = data[4:-4] + bytes(4) if magic == b'CAN2' else data[4:]
                    self.assertLess(self.check(name, magic + body), 0, magic)

    def test_optional_soul_section(self):
        bank = struct.pack('<4sII', b'CAN3', 0, 1)
        header = struct.pack('<4sI', b'SL01', 1)
        row = struct.pack('<III3fII', 0, 4, 0x8cde60d0, 25., -32., 1.5, 78, 2)
        self.assertEqual(self.check('cans', bank + header + row), 0)
        for extra in (b'S', header[:-1], header + row[:-1], header + row + bytes(1),
                      struct.pack('<4sI', b'SL01', 0), b'BAD!' + header[4:] + row):
            self.assertLess(self.check('cans', bank + extra), 0)
        for at, value in ((0, 1), (4, 5), (12, 0x7fc00000), (24, 102), (28, 3)):
            with self.subTest(at=at, value=value):
                bad = bytearray(row)
                struct.pack_into('<I', bad, at, value)
                self.assertLess(self.check('cans', bank + header + bad), 0)

    def test_font_keeps_original_glyph_texels(self):
        for name,cw,cols in (('font',12,42),('wide_font',24,21)):
            data=struct.pack('<4s5I',b'FNT2',512,512,cw,24,cols)+bytes(64+512*256)
            self.assertEqual(self.check(name,data),0)
            # An accidentally downsampled sheet must not silently soften text.
            reduced=struct.pack('<4s5I',b'FNT2',256,256,cw,24,cols)+bytes(64+256*128)
            self.assertLess(self.check(name,reduced),0)
        vertices=(C.c_float*4096)()
        count=self.lib.trace_font(b'ABC\x81\x40Z',vertices)
        self.assertEqual(count,40)
        for i,cw in enumerate((12,12,12,24,12)):
            a=vertices[i*8:i*8+4];b=vertices[i*8+4:i*8+8]
            self.assertEqual((b[2]-a[2])*512,cw)
            self.assertEqual((b[3]-a[3])*512,24)
            self.assertEqual(b[0]-a[0],cw*.75)
            self.assertEqual(b[1]-a[1],24*.625)

    def test_movie_punctuation_after_gameplay_font_release(self):
        palette=bytes(range(64))
        wide=bytes((i*7+i//256)%251 for i in range(512*256))
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)
            (p/'fontmain.bin').write_bytes(struct.pack('<4s5I',b'FNT2',512,512,12,24,42)+palette+bytes(len(wide)))
            (p/'fontwide.bin').write_bytes(struct.pack('<4s5I',b'FNT2',512,512,24,24,21)+palette+wide)
            prev=Path.cwd()
            try:
                os.chdir(p)
                self.assertEqual(self.lib.check_font(b'fontmain.bin'),0)
                self.assertEqual(self.lib.check_wide_font(b'fontwide.bin'),0)
                self.lib.font_real_free_wide()
                self.assertEqual(self.lib.font_real_wide_ready(),0)
                self.assertTrue(self.lib.check_cached_caption_symbols(wide[23*256:49*256]))
                vertices=(C.c_float*4096)()
                marks=bytes.fromhex('8163816581678168')
                self.assertEqual(self.lib.trace_font(marks,vertices),32)
                for i,code in enumerate((0x8163,0x8165,0x8167,0x8168)):
                    x,y,u,v=vertices[i*8:i*8+4]
                    self.assertEqual((x,y),(7+18*i,13))
                    self.assertEqual((u*512,v*512),(((code-0x8140)%21)*24,216))
            finally:
                os.chdir(prev)

    def test_prepared_current_assets(self):
        supplied = os.environ.get('JGR_TEST_ASSETS')
        if not supplied:
            self.skipTest('Set JGR_TEST_ASSETS to check a prepared installation')
        checked = 0
        for path in Path(supplied).rglob('*'):
            if not path.is_file():
                continue
            with path.open('rb') as stream:
                magic = stream.read(4)
            name = {b'CAN3': 'cans', b'SPT6': 'spots', b'PED3': 'peds', b'FNT2': 'font'}.get(magic)
            if name:
                if name == 'font' and struct.unpack_from('<I', path.read_bytes(), 12)[0] == 24:
                    name = 'wide_font'
                with self.subTest(path=path.name):
                    self.assertEqual(getattr(self.lib, 'check_' + name)(os.fsencode(path)), 0)
                checked += 1
        self.assertGreater(checked, 0)

    def test_prepared_texture_dimensions_preserve_atlases(self):
        supplied=os.environ.get('JGR_TEST_ASSETS')
        if not supplied:self.skipTest('Set JGR_TEST_ASSETS for prepared texture cap checks')
        atlases={'fontmain.bin','fontwide.bin','garage_disp.bin','markedit_disp.bin',
                 'practicehud_tex.bin','grind_signs.jgc','kogane_house.jgc','radio.jgc',
                 'ending25.jgc','movie25.jgc','movie29.jgc','movie31.jgc','movie32.jgc','movie33.jgc'}
        atlases.update(f'staff{i:02d}.bin' for i in range(20))
        checked=0
        reference=os.environ.get('JGR_TEST_TEXTURE_REFERENCE')
        for path in Path(supplied).iterdir():
            if path.suffix not in ('.jgc','.jgs','.bin'):continue
            with path.open('rb') as stream:
                header=stream.read(68);magic=header[:4];dimensions=[]
                if magic in (b'JGC1',b'JGC2',b'JGC3'):
                    h=struct.unpack('<4s16I',header);count,offset=h[6],h[13]
                elif magic==b'JGS1':
                    h=struct.unpack_from('<4s11I',header);count,offset=h[1],h[6]
                elif magic==b'FNT2':
                    width,height=struct.unpack_from('<2I',header,4)
                    self.assertEqual(path.stat().st_size,24+64+width*height//2,path.name)
                    dimensions=[(width,height)]
                elif magic==b'TEX1':
                    count=struct.unpack_from('<I',header,4)[0];offset=8
                    for _ in range(count):
                        stream.seek(offset);size=struct.unpack('<2H',stream.read(4));dimensions.append(size)
                        offset+=4+size[0]*size[1]*2
                    self.assertEqual(offset,path.stat().st_size,path.name)
                else:continue
                if magic.startswith((b'JGC',b'JGS')):
                    stream.seek(offset);table=stream.read(count*16)
                    # Check complete GE image spans, including tile padding on tiny mips.
                    spans=set()
                    for i in range(count):
                        w,h,_,layout,clut,pixels=struct.unpack_from('<4H2I',table,i*16)
                        dimensions.append((w,h))
                        self.assertEqual((clut|pixels)&15,0,(path.name,i))
                        if layout and magic.startswith(b'JGC'):
                            indexed=bool(layout&0x40)
                            self.assertIn((layout&~0x40)>>4,(1,2,3))
                            self.assertEqual(w,h)
                            self.assertGreaterEqual(w,8)
                            self.assertEqual(layout&15,min(7,w.bit_length()-1))
                            widths=[w>>l for l in range((layout&15)+1)]
                            if indexed:
                                palette_bytes=pixels-clut
                                self.assertTrue(0<palette_bytes<=512 and palette_bytes%32==0)
                                spans.add((clut,pixels))
                                size=sum(max(16,width)*max(8,width) for width in widths)
                            else:
                                self.assertEqual(clut,pixels)
                                size=sum(2*max(8,width)**2 for width in widths)
                            spans.add((pixels,pixels+size))
                            continue
                        self.assertTrue(w>=16 and h>=8,(path.name,i,w,h))
                        self.assertLessEqual(clut+1024,pixels,(path.name,i))
                        spans.update(((clut,clut+1024),(pixels,pixels+w*h)))
                    previous_end=offset+len(table)
                    for start,end in sorted(spans):
                        self.assertLessEqual(previous_end,start,path.name)
                        previous_end=end
                    self.assertLessEqual(previous_end,path.stat().st_size,path.name)
                for i,(width,height) in enumerate(dimensions):
                    benten_skyline=path.name in ('movie14.jgc','movie15.jgc') and i==73
                    if benten_skyline:self.assertEqual((width,height),(512,512))
                    stage_atlas=path.name=='stage6.jgs' and i==131
                    if stage_atlas:self.assertEqual((width,height),(512,128))
                    limit=512 if path.name in atlases or benten_skyline or stage_atlas else 256
                    self.assertFalse((width&(width-1)) or (height&(height-1)),(path.name,i,width,height))
                    self.assertTrue(0<width<=limit and 0<height<=limit,(path.name,i,width,height))
                    checked+=1
        movie=(Path(supplied)/'movie01.jgc').read_bytes()
        header=struct.unpack_from('<4s16I',movie)
        self.assertEqual(struct.unpack_from('<2H',movie,header[13]+16*16),(256,128))
        if reference:
            for name in atlases:
                self.assertEqual((Path(supplied)/name).read_bytes(),(Path(reference)/name).read_bytes(),name)
        for kind,(width,height) in zip('sml',((128,128),(256,128),(256,128))):
            for i in range(34):
                path=Path(supplied)/'grf'/f'{kind}{i:02d}.bin'
                self.assertEqual(path.stat().st_size,width*height*2,path.name)
        self.assertGreater(checked,0)


if __name__ == '__main__':
    unittest.main()
