"""Exercise actual shadow adapter commands and hostile asset boundaries."""
from pathlib import Path
import hashlib
import math
import os
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
# Counts, pieces, bindings, faces and normals from the former runtime builder.
AUTHORED_PROXY_SHA256='7ec1997f9558830c3905312e8e74065ed32c2f040fee1f21f12166864275fcf0'
# The shipping configuration comes from the same header used by the game Makefile.
SHADOW_CONFIGS = {
    'original': ['-DJGR_SHADOW_SOURCE_PROXY=1', '-DJGR_SHADOW_TWELVE_PIECES=0'],
    'reduced': ['-DJGR_SHADOW_SOURCE_PROXY=0', '-DJGR_SHADOW_TWELVE_PIECES=0'],
    'twelve': [],
}
VERTICES=((-1,-1,-1),(1,-1,-1),(1,1,-1),(-1,1,-1),(-1,-1,1),(1,-1,1),(1,1,1),(-1,1,1))
INDICES=(0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,3,7,6,3,6,2,0,4,7,0,7,3,1,2,6,1,6,5)

def assets():
    vertices=b''.join(struct.pack('<3f',*v) for v in VERTICES)
    matrix=(1,0,0,0,0,1,0,0,0,0,1,-6)
    city=(struct.pack('<4s7I4f',b'JSH1',1,1,1,1,48,80,304,0,-1,0,500)+
          struct.pack('<4I4f',136,8,232,36,0,0,0,2)+struct.pack('<HHI12f',0,0,0,*matrix)+
          vertices+struct.pack('<36H',*INDICES))
    strips=b''.join(struct.pack('<4h',3,*INDICES[i:i+3]) for i in range(0,36,3))
    player=struct.pack('<4s7I',b'PSH1',16,128,768,160,1120,2656,4192)
    player+=b''.join(struct.pack('<2I',i,1) for i in range(16))
    player+=b''.join(struct.pack('<hH3f3i3f5I',-1,0,2,1,-6,0,0,0,1,1,1,i*8,8,i*48,48,12) for i in range(16))
    player+=vertices*16+strips*16
    assert len(city)==304 and len(player)==4192
    return city,player

def play_skeletons():
    """An authored-skeleton-shaped fixture that exercises all ten hull groups."""
    parents=(-1,0,1,2,3,1,5,6,1,8,9,10,9,12,13,14,9,16,17,18)
    ranges=bytearray()
    nodes=bytearray()
    vertices=bytearray()
    indices=bytearray()
    strips=b''.join(struct.pack('<4h',3,*INDICES[i:i+3]) for i in range(0,36,3))
    for model in range(16):
        ranges+=struct.pack('<2I',model*len(parents),len(parents))
        for bone,parent in enumerate(parents):
            nv,ni,ns=(8,48,12) if bone else (0,0,0)
            nodes+=struct.pack('<hH3f3i3f5I',parent,0,0,0,0,0,0,0,1,1,1,
                               len(vertices)//12,nv,len(indices)//2,ni,ns)
            if bone:
                vertices+=b''.join(struct.pack('<3f',x*(1+model/16),y,z) for x,y,z in VERTICES)
                indices+=strips
    node_offset=32+len(ranges)
    vertex_offset=node_offset+len(nodes)
    index_offset=vertex_offset+len(vertices)
    return (struct.pack('<4s7I',b'PSH1',len(nodes)//60,len(vertices)//12,len(indices)//2,
                        node_offset,vertex_offset,index_offset,index_offset+len(indices))+
            ranges+nodes+vertices+indices)

class LevelShadows(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory(prefix='jgr-level-shadows-');cls.work=Path(cls.temp.name)
        header=(ROOT/'psp/tests/render_stubs/pspgu.h').read_text().replace('enabled[10]','enabled[24]')
        header=header.replace('#define GU_KEEP 0','#define GU_KEEP 0\n#define GU_LIGHTING 10\n#define GU_EQUAL 2\n#define GU_REPLACE 2\n#define GU_INVERT 3')
        header=header.replace('assert(s==128);','clear_value=s;')
        header=header.replace('gu_clear=bits;','gu_clear=bits;shadow_test_clear(bits);')
        header='static unsigned clear_value;\n'+header
        (cls.work/'pspgu.h').write_text(header)
        (cls.work/'pspgum.h').write_text((ROOT/'psp/tests/render_stubs/pspgum.h').read_text())
        kernel=(ROOT/'psp/tests/stubs/pspkernel.h').read_text().replace(
            'static inline unsigned sceKernelGetSystemTimeLow(void){return 0;}',
            'static unsigned shadow_test_clock_reads;\n'
            'static inline unsigned sceKernelGetSystemTimeLow(void){return ++shadow_test_clock_reads*10u;}')
        (cls.work/'pspkernel.h').write_text(kernel)
        command=['cc','-std=gnu99','-O1','-g','-ffp-contract=off',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections',
            '-DJGR_DIAGNOSTICS=0','-DJGR_TEST_GUM_MODEL=1','-I'+str(cls.work),'-Ipsp/src','-Ipsp/tests/stubs',
            'psp/tests/level_shadows.c','psp/src/level_shadow.c','psp/src/shadow_city_job.c','psp/src/charpose.c',
            '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm']
        def compile_probe(name,flags):
            exe=cls.work/name
            subprocess.run([*command,*flags,'-o',str(exe)],cwd=ROOT,check=True,capture_output=True,text=True)
            return exe
        cls.exe=compile_probe('original',SHADOW_CONFIGS['original'])
        cls.proxy_exe=compile_probe('reduced',SHADOW_CONFIGS['reduced'])
        cls.twelve_exe=compile_probe('twelve',['-include','psp/src/runtime_optimizations.h'])
        cls.sampled_exe=compile_probe('sampled',[*SHADOW_CONFIGS['original'],'-DJGR_FPS_SUMMARY=1'])
        cls.cost_exe=compile_probe('cost',[*SHADOW_CONFIGS['original'],'-DJGR_FPS_SUMMARY=1',
                                         '-DJGR_SHADOW_COST=1','psp/src/shadow_cost.c'])
        cls.city,cls.player=assets();(cls.work/'city').write_bytes(cls.city);(cls.work/'player').write_bytes(cls.player)
        cls.baker=cls.work/'bake'
        subprocess.run(['cc','-std=gnu99','-O2','-ffp-contract=off','-DJGR_SHADOW_PROXY_BAKE_CLI',
                        '-Ipsp/src','psp/src/portable_shadow_proxy_bake.c','-lm','-o',str(cls.baker)],
                       cwd=ROOT,check=True)
        if prepared:=os.environ.get('JGR_TEST_ASSETS'):
            cls.prepared_player=cls.work/'prepared'/'playershadows.bin'
            cls.prepared_player.parent.mkdir()
            cls.prepared_player.write_bytes((Path(prepared)/'playershadows.bin').read_bytes())
            subprocess.run([cls.baker,cls.prepared_player,cls.prepared_player.with_name('playershadowproxy.bin')],check=True)

    @classmethod
    def tearDownClass(cls):cls.temp.cleanup()
    def run_probe(self,*args):
        result=subprocess.run([str(self.exe),*map(str,args)],cwd=ROOT,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        return result.stdout
    def test_shadow_frame_ownership(self):
        exe=self.work/'frame'
        subprocess.run(['cc','-std=gnu99','-O1','-g','-ffp-contract=off',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections',
            '-DJGR_DIAGNOSTICS=0','-Ipsp/tests/stubs','-Ipsp/src','psp/tests/shadow_frame.c',
            'psp/src/shadow_city_job.c','psp/src/shadow_frame_packet.c','psp/src/level_shadow.c','psp/src/charpose.c',
            '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)],
            cwd=ROOT,check=True)
        sparse=self.work/'sparse-city'
        sparse.write_bytes(self.city[:-2*len(INDICES)]+struct.pack('<36H',*(min(i,6) for i in INDICES)))
        subprocess.run([str(exe),str(self.work/'city'),str(self.work/'player'),str(sparse)],cwd=ROOT,check=True)
    def test_shared_shibuya_city_shadow(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        exe=self.work/'shared-city'
        subprocess.run(['cc','-std=gnu99','-O2','-ffp-contract=off','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-DJGR_DIAGNOSTICS=0',
            '-DJGR_TEST_GUM_MODEL=1','-DJGR_SHADOW_SOURCE_PROXY=1','-I'+str(self.work),'-Ipsp/src','-Ipsp/tests',
            '-Ipsp/tests/stubs','psp/tests/shadow_shared_city.c','psp/src/charpose.c','psp/src/shadow_frame_packet.c',
            'psp/src/shadow_city_job.c','-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections',
            '-lm','-o',str(exe)],cwd=ROOT,check=True)
        # Exercise the actual preparation and strict gameplay loader, including old packs.
        city=self.work/'prepared'/'shadows1.bin'
        city.write_bytes((Path(assets)/city.name).read_bytes())
        build=self.work/'city-bake'
        subprocess.run(['cc','-std=gnu99','-O2','-ffp-contract=off','-DJGR_SHADOW_CITY_BAKE_CLI','-x','c',
                        'psp/src/portable_shadow_city_bake.h','-lm','-o',build],cwd=ROOT,check=True)
        companion=city.with_name('cityshadowlod1.bin')
        subprocess.run([build,city,companion],check=True)
        subprocess.run([exe,city,self.prepared_player],check=True)
        encoded=companion.read_bytes()
        offsets=struct.unpack_from('<III',encoded,20)
        for pos,value in [(16,0),(20,len(encoded)),(20,offsets[0]+1),(offsets[0]+4,257)]:
            bad=bytearray(encoded)
            struct.pack_into('<I',bad,pos,value)
            companion.write_bytes(bad)
            subprocess.run([exe,'--reject',city,self.prepared_player],check=True)
        companion.unlink()
        subprocess.run([exe,'--reject',city,self.prepared_player],check=True)


    def test_raster_and_hierarchies(self):
        self.assertIn('checks passed',self.run_probe(self.work/'city',self.work/'player'))
    def test_garage_and_movie_shadow_stream(self):
        exe=self.work/'garage-shadow'
        subprocess.run(['cc','-std=gnu99','-O2','-g','-ffp-contract=off','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Ipsp/tests/stubs','-Ipsp/src',
            'psp/tests/garage_shadow_async.c','psp/src/garage_shadow.c','psp/src/charpose.c',
            '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)],
            cwd=ROOT,check=True)
        args=[]
        if assets:=os.environ.get('JGR_TEST_ASSETS'):
            args=[str(Path(assets)/name) for name in ('garage.jgc','garageshadow.bin')]
        subprocess.run([str(exe),*args],cwd=ROOT,check=True)
    def test_unknown_skeleton_retains_original_geometry(self):
        result=subprocess.run([str(self.proxy_exe),str(self.work/'city'),str(self.work/'player')],
                              cwd=ROOT,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('checks passed',result.stdout)

    def proxy_bytes(self,city,player,stage=1,expected_status=0,exe=None):
        result=subprocess.run([exe or self.proxy_exe,'--proxy-bytes',city,player,str(stage)],capture_output=True)
        self.assertEqual(result.returncode,expected_status,result.stderr.decode())
        return result.stdout

    def test_baked_bank_roundtrip_and_boundaries(self):
        directory=self.work/'baked_fixture'
        directory.mkdir()
        city=self.work/'city'
        player=directory/'playershadows.bin'
        proxy=directory/'playershadowproxy.bin'
        player.write_bytes(play_skeletons())
        self.assertEqual(self.proxy_bytes(city,player),b'')
        self.assertEqual(self.proxy_bytes(city,player,exe=self.twelve_exe),b'')
        subprocess.run([self.baker,player,proxy],check=True)
        encoded=proxy.read_bytes()
        geometry=self.proxy_bytes(city,player)
        self.assertEqual(geometry[:16],bytes([10])*16)
        self.assertEqual(self.proxy_bytes(city,player,exe=self.twelve_exe)[:16],bytes([12])*16)
        self.assertEqual(hashlib.sha256(geometry).hexdigest(),
                         '07956ccf17fa352c5d28ff96faeb49008f86e0a90d479d9a01a431b11e7493f6')
        subprocess.run([self.baker,player,proxy],check=True)
        self.assertEqual(encoded,proxy.read_bytes())

        # Structural faults whose outer file size is still correct.
        _,_,_,nv,nt=struct.unpack_from('<4s4I',encoded)
        pieces=20+16
        vertices=pieces+16*10*8
        faces=vertices+nv*4
        normal_bones=faces+nt*3
        normals=normal_bones+nt
        for offset,fmt,value in [(0,'4s',b'BAD!'),(4,'I',len(encoded)-1),(12,'I',0xffffffff),
                                 (20,'B',11),(pieces,'H',1),(vertices,'H',65535),
                                 (vertices+2,'B',254),(faces,'B',255),(normal_bones,'B',254),
                                 (normals,'I',0x7f800000)]:
            with self.subTest(offset=offset):
                bad=bytearray(encoded)
                struct.pack_into('<'+fmt,bad,offset,value)
                proxy.write_bytes(bad)
                self.proxy_bytes(city,player,expected_status=1)
                self.proxy_bytes(city,player,expected_status=1,exe=self.twelve_exe)
        for size in (0,19,vertices-1,len(encoded)-1):
            with self.subTest(size=size):
                proxy.write_bytes(encoded[:size])
                self.proxy_bytes(city,player,expected_status=1)
        # Source-only debug rendering ignores the sidecar.
        self.assertEqual(self.proxy_bytes(city,player,exe=self.exe),b'')
        proxy.write_bytes(encoded)
        other=bytearray(player.read_bytes())
        struct.pack_into('<f',other,struct.unpack_from('<I',other,20)[0],-.875)
        player.write_bytes(other)
        self.proxy_bytes(city,player,expected_status=1)
        proxy.unlink()
        self.assertEqual(self.proxy_bytes(city,player),b'')

        # A failed rebuild must preserve the previous usable output.
        proxy.write_bytes(encoded)
        for bad_source in (other[:159],self.player):
            player.write_bytes(bad_source)
            result=subprocess.run([self.baker,player,proxy],capture_output=True)
            self.assertNotEqual(result.returncode,0)
            self.assertEqual(encoded,proxy.read_bytes())

    def test_baked_geometry_for_all_authored_characters(self):
        prepared=os.environ.get('JGR_TEST_ASSETS')
        if not prepared:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        geometry=self.proxy_bytes(Path(prepared)/'shadows6.bin',self.prepared_player,6)
        self.assertEqual(sum(geometry[:16]),159)
        self.assertEqual(hashlib.sha256(geometry).hexdigest(),AUTHORED_PROXY_SHA256)
    def test_prepared_city_banks_preserve_original_geometry(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        for stage in range(1,7):
            with self.subTest(stage=stage):
                self.run_probe(Path(assets)/f'shadows{stage}.bin',Path(assets)/'playershadows.bin',stage,1)

    def test_kogane_perimeter_shadow(self):
        prepared=os.environ.get('JGR_TEST_ASSETS')
        if not prepared:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        city=Path(prepared)/'shadows2.bin'
        def load(path):
            return subprocess.run([self.twelve_exe,'--city-bytes',path,self.prepared_player,'2'],
                                  check=True,capture_output=True).stdout

        source=city.read_bytes()
        loaded=load(city)
        models=struct.unpack_from('<I',source,20)[0]
        def face_normal(mesh,i,j,k):
            a=[q-p for p,q in zip(mesh[i],mesh[j])]
            b=[q-p for p,q in zip(mesh[i],mesh[k])]
            return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])

        expected=bytearray(source)
        for model,cap_faces,cap_vertices in ((41,303,186),(42,259,168)):
            with self.subTest(model=model):
                header=models+model*32
                vertices,nv,indices,ni,*center,source_radius=struct.unpack_from('<4I4f',source,header)
                radius=struct.unpack_from('<f',loaded,header+28)[0]
                before=list(struct.iter_unpack('<3f',source[vertices:indices]))
                after=list(struct.iter_unpack('<3f',loaded[vertices:indices]))
                angles=[[] for _ in before]
                count=0
                for face in struct.iter_unpack('<3H',source[indices:indices+ni*2]):
                    a,b=(face_normal(mesh,*face) for mesh in (before,after))
                    nx,ny,nz=a
                    length=math.hypot(nx,ny,nz)
                    if length:self.assertGreater(sum(x*y for x,y in zip(a,b)),0)
                    else:self.assertEqual(b,(0,0,0))
                    back=nz < -0.2*length if model==41 else nz>0.02*length and nx>0.05*length
                    if abs(ny)<0.005*length and back:
                        count+=1
                        for vertex in face:angles[vertex].append(math.atan2(nx,-nz))
                self.assertEqual(count,cap_faces)
                self.assertEqual(sum(bool(group) for group in angles),cap_vertices)
                self.assertEqual(len(set(after)),nv)
                if model==42:
                    limit=max(math.dist(vertex,center) for vertex in after)
                    self.assertGreater(limit,source_radius)
                    float32_ulp=2**(math.frexp(limit)[1]-24)
                    self.assertLessEqual(radius,limit+2*float32_ulp)
                    expected[header+28:header+32]=loaded[header+28:header+32]

                for old,new,panels in zip(before,after,angles):
                    self.assertLessEqual(math.dist(new,center),radius)
                    if not panels:
                        self.assertEqual(old,new)
                        continue
                    if model==42:
                        self.assertEqual(struct.pack('<3f',*new),struct.pack('<3f',old[0]+2,old[1],old[2]+2))
                        continue
                    # Offset each incident panel by two units. Their intersection lies
                    # on the angular bisector, at a greater distance for a corner.
                    left,right=min(panels),max(panels)
                    direction=(left+right)/2
                    distance=2/math.cos((right-left)/2)
                    self.assertAlmostEqual(new[0]-old[0],distance*math.sin(direction),delta=0.00004)
                    self.assertAlmostEqual(new[2]-old[2],-distance*math.cos(direction),delta=0.00004)
                    self.assertEqual(old[1],new[1])
                expected[vertices:indices]=loaded[vertices:indices]
        # Includes both model centers, every placement, every index and all other models.
        self.assertEqual(loaded,expected)

        # Rotate one unrelated triangle's indices. Its surface and winding are
        # identical, but it is a different, structurally valid bank of the same size.
        alternate=bytearray(source)
        other_indices=struct.unpack_from('<I',source,models+8)[0]
        i,j,k=struct.unpack_from('<3H',source,other_indices)
        struct.pack_into('<3H',alternate,other_indices,j,k,i)
        self.assertNotEqual(alternate,source)
        path=self.work/'alternate-kogane.bin'
        path.write_bytes(alternate)
        self.assertEqual(load(path),alternate)
    def test_clipper_exact_boundaries_and_work_reduction(self):
        # Count operations in temporary header copies, leaving the shipping
        # clipper free of counters and conditional instrumentation.
        for source,target in [('psp/src/shadow_clip.h','shadow_clip_counted.h'),
                              ('psp/tests/shadow_clip_reference.inc','shadow_clip_reference_counted.inc')]:
            header=(ROOT/source).read_text()
            body='{return p[0]*v[0]+p[1]*v[1]+p[2]*v[2]+p[3];}'
            self.assertEqual(header.count(body),1)
            (self.work/target).write_text(header.replace(body,body.replace('{return','{clip_distance_calls++;return')))
        for flags in [[],['-DJGR_TEST_COUNT_CLIP_WORK=1']]:
            exe=self.work/'clip'
            subprocess.run(['cc','-std=gnu99','-O2','-g','-Wall','-Wextra','-Werror','-ffp-contract=off',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(self.work),'-Ipsp/src','-Ipsp/tests',*flags,'psp/tests/shadow_clip.c','-lm','-o',str(exe)],
                cwd=ROOT,check=True,capture_output=True,text=True)
            result=subprocess.run([str(exe)],cwd=ROOT,check=True,capture_output=True,text=True,timeout=60)
            self.assertIn('checks passed',result.stdout)
            print(result.stdout,end='')
    def test_sampled_clock_budget_and_profile_reset(self):
        result=subprocess.run([str(self.sampled_exe),str(self.work/'city'),str(self.work/'player')],
                              cwd=ROOT,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('checks passed',result.stdout)
    def test_detailed_costs_from_real_geometry_and_packet_callbacks(self):
        result=subprocess.run([str(self.cost_exe),str(self.work/'city'),str(self.work/'player')],
                              cwd=ROOT,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('checks passed',result.stdout)
    def test_malformed_assets(self):
        for which,data,offset,value in (
            ('city',self.city,4,2),('city',self.city,12,0xffffffff),('city',self.city,48,0xffffffff),
            ('city',self.city,52,257),('city',self.city,60,0xffffffff),('city',self.city,64,0x7fc00000),
            ('city',self.city,88,0x7fc00000),('city',self.city,136,0x7f800000),
            ('city',self.city,232,0xffffffff),('player',self.player,12,0xffffffff),
            ('player',self.player,36,65),('player',self.player,160,0),('player',self.player,212,0xffffffff),
            ('player',self.player,2656,0x8000)):
            with self.subTest(asset=which,offset=offset):
                bad=bytearray(data);struct.pack_into('<I',bad,offset,value);(self.work/'bad').write_bytes(bad)
                self.run_probe(self.work/('bad' if which=='city' else 'city'),self.work/('bad' if which=='player' else 'player'),1,0)
        for which,data in (('city',self.city),('player',self.player)):
            for size in (0,31,47,80,159,len(data)-1):
                (self.work/'bad').write_bytes(data[:size])
                self.run_probe(self.work/('bad' if which=='city' else 'city'),self.work/('bad' if which=='player' else 'player'),1,0)
    def test_original_disc_banks(self):
        gdi=os.environ.get('JGR_TEST_GDI')
        if not gdi:self.skipTest('Set JGR_TEST_GDI to test original disc conversion')
        sys.path.insert(0,str(ROOT/'tools/portable'))
        from test_misc import Misc
        Misc.setUpClass()
        try:
            disc_banks=self.work/'disc_banks'
            disc_banks.mkdir()
            names=['playershadows.bin','playershadowproxy.bin']+[f'shadows{i}.bin' for i in range(1,7)]
            for name in names+[f'cityshadowlod{i}.bin' for i in (1,2,5)]:
                self.assertEqual(Misc.lib.convert(os.fsencode(gdi),name.encode(),os.fsencode(disc_banks/name)),0)
            for stage in range(1,7):
                inputs=(disc_banks/f'shadows{stage}.bin',disc_banks/'playershadows.bin',stage)
                self.run_probe(*inputs,1)
                self.run_probe('--prepared-city',*inputs)
            geometry=self.proxy_bytes(disc_banks/'shadows6.bin',disc_banks/'playershadows.bin',6)
            self.assertEqual(hashlib.sha256(geometry).hexdigest(),AUTHORED_PROXY_SHA256)
        finally:Misc.tearDownClass()

    def test_all_16_authored_animated_proxies(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        for shape,flags in SHADOW_CONFIGS.items():
            exe=self.work/f'animated_{shape}'
            subprocess.run(['cc','-std=gnu99','-O2','-g','-ffp-contract=off',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-ffunction-sections','-fdata-sections','-DJGR_DIAGNOSTICS=0',
                '-include','psp/src/runtime_optimizations.h',*flags,
                '-Ipsp/src','-Ipsp/tests','-Ipsp/tests/stubs',
                'psp/tests/shadow_proxy.c','psp/src/level_shadow.c','psp/src/charpose.c',
                '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)],
                cwd=ROOT,check=True,capture_output=True,text=True)
            args=[str(exe),str(Path(assets)/'shadows6.bin'),str(self.prepared_player),str(Path(assets)/'chars.jgc')]
            if shape=='reduced' and os.environ.get('JGR_TEST_SHADOW_REPORT'):
                args.append(os.environ['JGR_TEST_SHADOW_REPORT'])
            result=subprocess.run(args,cwd=ROOT,capture_output=True,text=True,timeout=120)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn(f'shape={shape} models=16',result.stdout);print(result.stdout,end='')

    def test_player_screen_coverage_and_clipping_budget(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        # Retain the original frozen geometry oracle and exercise ME packet
        # clipping and GE import for each animated shape configuration.
        for shape,flags in SHADOW_CONFIGS.items():
            exe=self.work/f'player_screen_{shape}'
            subprocess.run(['cc','-std=gnu99','-O2','-g','-ffp-contract=off',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-ffunction-sections','-fdata-sections','-DJGR_DIAGNOSTICS=0','-DJGR_TEST_GUM_MODEL=1',
                '-include','psp/src/runtime_optimizations.h',*flags,
                '-I'+str(self.work),'-Ipsp/src','-Ipsp/tests','-Ipsp/tests/stubs',
                'psp/tests/shadow_player_screen.c','psp/src/charpose.c','psp/src/shadow_frame_packet.c',
                '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)],
                cwd=ROOT,check=True,capture_output=True,text=True)
            args=[str(exe),str(Path(assets)/'shadows6.bin'),str(self.prepared_player)]
            modes=[[],[str(Path(assets)/'chars.jgc')]] if shape=='original' else [[str(Path(assets)/'chars.jgc')]]
            for motion in modes:
                result=subprocess.run(args+motion,cwd=ROOT,capture_output=True,text=True,timeout=120)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                if motion and shape in ('original','twelve'):
                    self.assertIn('Five-caster high water',result.stdout)
                self.assertIn('checks passed',result.stdout);print(result.stdout,end='')

if __name__=='__main__':unittest.main()
