"""Colour/alpha precision at unchanged resolution; no game data required."""
import ctypes as C
import importlib.util
from pathlib import Path
import random
import subprocess
import tempfile
import unittest
from PIL import Image

ROOT=Path(__file__).resolve().parents[2]

class DetailPalette(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory(prefix='jgr-detail-palette-')
        cls.path=Path(cls.tmp.name)
        subprocess.run(['cc','-std=c99','-O2','-Wall','-Wextra','-Werror',
            '-shared','-fPIC','-I'+str(ROOT/'psp/src'),
            str(ROOT/'psp/src/portable_indexed.c'),'-lm','-o',str(cls.path/'indexed.so')],check=True)
        cls.lib=C.CDLL(str(cls.path/'indexed.so'))
        for name in ('jgr_indexed_memory',):
            getattr(cls.lib,name).argtypes=[C.c_void_p]+[C.c_uint]*4+[C.c_void_p,C.c_size_t,C.POINTER(C.c_uint)]

    @classmethod
    def tearDownClass(cls):cls.tmp.cleanup()

    def encode(self,pixels,w=128,h=128,detail=True):
        source=C.create_string_buffer(pixels);output=C.create_string_buffer(1024+w*h);flags=C.c_uint(99)
        fn=self.lib.jgr_indexed_memory
        status=fn(source,w,h,w,h,output,len(output),C.byref(flags))
        self.assertEqual(status,0);self.assertEqual(flags.value,int(any(pixels[i]<255 for i in range(3,len(pixels),4))))
        data=output.raw;decoded=bytearray(w*h*4)
        for y in range(h):
            for x in range(w):
                at=(y//8)*(w*8)+(x//16)*128+(y%8)*16+x%16
                index=data[1024+at];decoded[(y*w+x)*4:(y*w+x+1)*4]=data[index*4:index*4+4]
        return data,bytes(decoded)

    def test_subtle_colours_are_lossless_when_they_fit(self):
        for colors in (1,14,38,256):
            with self.subTest(colors=colors):
                palette=[bytes((i,i,i,255)) for i in range(colors)]
                pixels=b''.join(palette[i%colors] for i in range(16384))
                _,decoded=self.encode(pixels)
                self.assertEqual(decoded,pixels)

    def test_low_contrast_detail_improves_without_dithering(self):
        rng=random.Random(19)
        pixels=b''.join(bytes((80+rng.randrange(32),88+rng.randrange(32),90+rng.randrange(32),255)) for _ in range(16384))
        old=Image.frombytes('RGBA',(128,128),pixels).quantize(256,method=Image.Quantize.FASTOCTREE).convert('RGBA').tobytes()
        _,new=self.encode(pixels)
        error=lambda actual:sum((int(a)-int(b))**2 for i,(a,b) in enumerate(zip(pixels,actual)) if i%4!=3)
        self.assertLess(error(new),error(old)/8)
        self.assertLessEqual(len({new[i:i+4] for i in range(0,len(new),4)}),256)

    def test_histogram_order_does_not_change_palette(self):
        rng=random.Random(23);pixels=[bytes((rng.randrange(80,100),rng.randrange(85,105),rng.randrange(90,110),255)) for _ in range(16384)]
        a,_=self.encode(b''.join(pixels));rng.shuffle(pixels);b,_=self.encode(b''.join(pixels))
        self.assertEqual(a[:1024],b[:1024])

    def test_weighted_splits_and_palette_ties_match_reference(self):
        spec=importlib.util.spec_from_file_location('texture_palette',ROOT/'decompile/tools/texture_palette.py')
        reference=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(reference)
        w,h=64,32
        # The most frequent colour is last on all three axes. The opaque grid
        # has equal axis ranges and repeated coordinates. Mixed alpha exercises
        # both sides of the alpha-test boundary and its doubled distance weight.
        grid=[(r,g,b,255) for r in range(0,256,32) for g in range(0,256,32) for b in range(0,256,32)]
        groups=[(r,g,b,(0,1,31,32,33,128,254,255)[i%8]) for i,(r,g,b,_) in enumerate(grid)]
        for name,colors in [('opaque',grid),('mixed',groups)]:
            with self.subTest(name=name):
                pixels=colors+[(255,255,255,255)]*(w*h-len(colors))
                random.Random(37).shuffle(pixels)
                raw=b''.join(bytes(p) for p in pixels)
                palette,indices=reference.quantize_rgba(Image.frombytes('RGBA',(w,h),raw))
                swizzled=b''.join(indices[y*w+x:y*w+x+16]
                                  for top in range(0,h,8) for x in range(0,w,16) for y in range(top,top+8))
                actual,_=self.encode(raw,w,h)
                self.assertEqual(actual,palette+swizzled)

    def test_rgba_exact_palette_and_alpha_test_boundary(self):
        palette=[bytes((70+i%7,80+i%11,90+i%13,i)) for i in range(256)]
        pixels=b''.join(palette[i%256] for i in range(16384))
        _,decoded=self.encode(pixels)
        self.assertEqual(decoded,pixels)
        rng=random.Random(93)
        pixels=b''.join(bytes((rng.randrange(256),rng.randrange(256),rng.randrange(256),(0,1,32,33,128,254,255)[i%7])) for i in range(16384))
        _,decoded=self.encode(pixels)
        for a,b in zip(pixels[3::4],decoded[3::4]):
            self.assertEqual(a==0,b==0)
            self.assertEqual(a==255,b==255)
            self.assertEqual(a>32,b>32)

    def test_unsupported_input_is_rejected_before_writing_output(self):
        for w,h,alpha,capacity in ((15,8,255,1152),(16,7,255,1152),(16,8,255,1151)):
            src=C.create_string_buffer(bytes((90,91,92,alpha))*w*h)
            out=C.create_string_buffer(b'X'*capacity);flags=C.c_uint(99)
            self.assertEqual(self.lib.jgr_indexed_memory(src,w,h,w,h,out,capacity,C.byref(flags)),-1)
            self.assertEqual(out.raw[:capacity],b'X'*capacity)
            self.assertEqual(flags.value,99)

    def test_native_allocator_and_bounds_under_sanitizers(self):
        source=self.path/'sanitized.c';exe=self.path/'sanitized'
        source.write_text('''#include "portable_indexed.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
int main(void){
 unsigned char *p=malloc(65536),*o=malloc(17408);assert(p&&o);unsigned flags=99;
 for(unsigned i=0;i<16384;i++){p[i*4]=80+i%14;p[i*4+1]=90+i%14;p[i*4+2]=100+i%14;p[i*4+3]=255;}
 assert(!jgr_indexed_memory(p,128,128,128,128,o,17408,&flags)&&!flags);
 for(unsigned y=0;y<128;y++)for(unsigned x=0;x<128;x++){
  unsigned at=y/8*1024+x/16*128+y%8*16+x%16;
  assert(!memcmp(p+(y*128+x)*4,o+4*o[1024+at],4));
 }
 p[3]=254;assert(!jgr_indexed_memory(p,128,128,128,128,o,17408,&flags)&&flags);
 free(o);free(p);return 0;
}''')
        subprocess.run(['cc','-std=c99','-O1','-g','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I'+str(ROOT/'psp/src'),str(source),
            str(ROOT/'psp/src/portable_indexed.c'),'-lm','-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)

if __name__=='__main__':unittest.main()
