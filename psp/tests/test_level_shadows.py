"""Exercise actual shadow adapter commands and hostile asset boundaries."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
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

class LevelShadows(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory(prefix='jgr-level-shadows-');cls.work=Path(cls.temp.name)
        header=(ROOT/'psp/tests/render_stubs/pspgu.h').read_text().replace('enabled[10]','enabled[24]')
        header=header.replace('#define GU_KEEP 0','#define GU_KEEP 0\n#define GU_LIGHTING 10\n#define GU_EQUAL 2\n#define GU_REPLACE 2')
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
        cls.exe=cls.work/'test';command=['cc','-std=gnu99','-O1','-g','-ffp-contract=off',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections',
            '-DJGR_DIAGNOSTICS=0','-DJGR_TEST_GUM_MODEL=1','-DJGR_SHADOW_SOURCE_PROXY=1','-I'+str(cls.work),'-Ipsp/src','-Ipsp/tests/stubs',
            'psp/tests/level_shadows.c','psp/src/level_shadow.c','psp/src/shadow_city_job.c','psp/src/charpose.c',
            '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(cls.exe)]
        subprocess.run(command,cwd=ROOT,check=True,capture_output=True,text=True)
        cls.proxy_exe=cls.work/'proxy_fallback'
        subprocess.run([arg.replace('-DJGR_SHADOW_SOURCE_PROXY=1','-DJGR_SHADOW_SOURCE_PROXY=0') for arg in command[:-1]]+[str(cls.proxy_exe)],
                       cwd=ROOT,check=True,capture_output=True,text=True)
        cls.sampled_exe=cls.work/'sampled'
        subprocess.run(command[:-1]+[str(cls.sampled_exe),'-DJGR_FPS_SUMMARY=1'],
                       cwd=ROOT,check=True,capture_output=True,text=True)
        cls.cost_exe=cls.work/'cost'
        subprocess.run(command[:-1]+[str(cls.cost_exe),'-DJGR_FPS_SUMMARY=1','-DJGR_SHADOW_COST=1','psp/src/shadow_cost.c'],
                       cwd=ROOT,check=True,capture_output=True,text=True)
        cls.city,cls.player=assets();(cls.work/'city').write_bytes(cls.city);(cls.work/'player').write_bytes(cls.player)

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
        subprocess.run([str(exe),str(self.work/'city'),str(self.work/'player')],cwd=ROOT,check=True)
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
    def test_prepared_city_banks_preserve_original_geometry(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        for stage in range(1,7):
            with self.subTest(stage=stage):
                self.run_probe(Path(assets)/f'shadows{stage}.bin',Path(assets)/'playershadows.bin',stage,1)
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
            for name in ['playershadows.bin']+[f'shadows{i}.bin' for i in range(1,7)]:
                self.assertEqual(Misc.lib.convert(os.fsencode(gdi),name.encode(),os.fsencode(self.work/name)),0)
            for stage in range(1,7):self.run_probe(self.work/f'shadows{stage}.bin',self.work/'playershadows.bin',stage,1)
        finally:Misc.tearDownClass()

    def test_all_16_authored_animated_proxies(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        exe=self.work/'animated_proxies'
        subprocess.run(['cc','-std=gnu99','-O2','-g','-ffp-contract=off',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-ffunction-sections','-fdata-sections','-DJGR_DIAGNOSTICS=0',
            '-Ipsp/src','-Ipsp/tests','-Ipsp/tests/stubs',
            'psp/tests/shadow_proxy.c','psp/src/level_shadow.c','psp/src/charpose.c',
            '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)],
            cwd=ROOT,check=True,capture_output=True,text=True)
        report=os.environ.get('JGR_TEST_SHADOW_REPORT')
        args=[str(exe),str(Path(assets)/'shadows6.bin'),str(Path(assets)/'playershadows.bin'),str(Path(assets)/'chars.jgc')]
        if report:args.append(report)
        result=subprocess.run(args,cwd=ROOT,capture_output=True,text=True,timeout=120)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('models=16',result.stdout);print(result.stdout,end='')

    def test_player_screen_coverage_and_clipping_budget(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS to prepared assets')
        # Source geometry retains its frozen pre-optimization pixel oracle.
        # Reduced geometry intentionally differs: compare the same new
        # animated caster with original versus batched GE submission order.
        for source in (1,0):
            exe=self.work/f'player_screen_{source}'
            subprocess.run(['cc','-std=gnu99','-O2','-g','-ffp-contract=off',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-ffunction-sections','-fdata-sections','-DJGR_DIAGNOSTICS=0','-DJGR_TEST_GUM_MODEL=1',
                f'-DJGR_SHADOW_SOURCE_PROXY={source}',
                '-I'+str(self.work),'-Ipsp/src','-Ipsp/tests','-Ipsp/tests/stubs',
                'psp/tests/shadow_player_screen.c','psp/src/charpose.c','psp/src/shadow_frame_packet.c',
                '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)],
                cwd=ROOT,check=True,capture_output=True,text=True)
            args=[str(exe),str(Path(assets)/'shadows6.bin'),str(Path(assets)/'playershadows.bin')]
            if not source:args.append(str(Path(assets)/'chars.jgc'))
            result=subprocess.run(args,cwd=ROOT,capture_output=True,text=True,timeout=120)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('checks passed',result.stdout);print(result.stdout,end='')

if __name__=='__main__':unittest.main()
