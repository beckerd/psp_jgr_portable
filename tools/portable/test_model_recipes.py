"""Metadata validation and full native-GDI parity for base model jobs."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
import model_recipes

ROOT = Path(__file__).resolve().parents[2]
DRIVER = r'''
#include "portable_models_jobs.h"
#include "portable_scratch.h"
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv){
 if(argc==3 && !strcmp(argv[1],"lights")){JgrDisc *d=NULL;char error[256];JgrModelLight light;if(jgr_disc_open(&d,argv[2],error,sizeof error))return 7;int r=jgr_model_baked_light(d,&light);jgr_disc_close(d);if(r)return 8;return fwrite(&light,1,sizeof light,stdout)==sizeof light?0:9;}
 if(argc<3)return 2;FILE *plan=fopen(argv[2],"rb");if(!plan)return 3;
 fseek(plan,0,SEEK_END);long n=ftell(plan);if(n<0||n>0x7fffffff)return 4;fseek(plan,7,SEEK_SET);
 if(!strcmp(argv[1],"validate")){int r=jgr_model_recipe_validate(plan,0,(uint32_t)n);if(ftell(plan)!=7)return 5;fclose(plan);return r?1:0;}
 if(argc!=6 && argc!=7)return 6;JgrDisc *disc=NULL;char error[256];if(jgr_disc_open(&disc,argv[3],error,sizeof error)){fprintf(stderr,"disc: %s\n",error);return 7;}
 jgr_scratch_setup_phase(0);
 int spill=!strcmp(argv[1],"spill");
 if(spill){JgrScratchPool *pool=jgr_scratch_begin();if(!pool)return 10;pool->budget=0;}
 FILE *out=fopen(argv[5],"wb"),*lighting=argc==7?fopen(argv[6],"wb"):NULL;int r=out && (argc==6 || lighting)?jgr_models_convert_with_lighting(disc,plan,0,(uint32_t)n,argv[4],out,lighting):-1;
 if(r)fprintf(stderr,"%s\n",jgr_models_error());
 if(spill)jgr_scratch_end();if(lighting)fclose(lighting);if(out)fclose(out);jgr_disc_close(disc);fclose(plan);return r?8:0;
}
'''


class ModelRecipes(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shutil.which('cc'):
            raise unittest.SkipTest('Host C compiler unavailable')
        cls.tmp = tempfile.TemporaryDirectory(prefix='jgr-model-recipe-')
        cls.work = Path(cls.tmp.name)
        (cls.work/'driver.c').write_text(DRIVER)
        cls.driver = cls.work/'driver'
        sources = ['portable_models_jobs.c', 'portable_models_colors.c', 'portable_models_pack.c', 'portable_models.c', 'portable_disc.c',
                   'portable_convert.c', 'portable_indexed.c', 'portable_scratch.c']
        subprocess.run(['cc', '-std=gnu99', '-O2', '-ffp-contract=off', '-Wall', '-Wextra',
                        '-I', str(ROOT/'psp/src'), str(cls.work/'driver.c'),
                        *[str(ROOT/'psp/src'/n) for n in sources], '-lm', '-o', str(cls.driver)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def validate(self, block):
        plan = self.work/'test.recipe'
        plan.write_bytes(block)
        return subprocess.run([self.driver, 'validate', plan], capture_output=True).returncode

    def test_play_and_raw_metadata(self):
        for specs in (["Example:afs/PLAYER/000_dat.bin:afs/PLAYER/001_txr.bin:0,0,0,0:mot=4"],
                      ["Example:afs/ENEMY/001_dat.bin:afs/ENEMY/000_txr.bin:0,0,0,0:rawat:1000:1040:1080,1100:tex=2"]):
            recipe = model_recipes.recipe(specs)
            self.assertEqual(recipe['operation'], 30)
            self.assertEqual(recipe['args'], (0, 0, 0, 0))
            self.assertEqual(self.validate(recipe['block']), 0)

    def test_atlas_limits_and_standalone_axis_cap(self):
        jobs=model_recipes.recipes()
        self.assertEqual(model_recipes.power_of_two(512),512)
        for name in ('grind_signs.jgc','kogane_house.jgc','radio.jgc','movie25.jgc'):
            header=struct.unpack_from('<8s6I',jobs[name]['block'])
            self.assertEqual(header[4],512,name)
            self.assertFalse(header[5]&32768,name)
        single=jobs['movie01.jgc']['block']
        header=struct.unpack_from('<8s6I',single)
        self.assertEqual(header[4],128)
        self.assertEqual(jobs['movie01.jgc']['options']['texmax-overrides'],'16:256')
        self.assertTrue(header[5]&32768)
        self.assertEqual(self.validate(single),0)
        for name in ('movie14.jgc', 'movie15.jgc'):
            self.assertEqual(jobs[name]['options']['texmax'],128)
            self.assertEqual(jobs[name]['options']['texmax-overrides'],'74:512')
            self.assertEqual(self.validate(jobs[name]['block']),0)

    def test_public_metadata_needs_no_private_inputs(self):
        jobs = model_recipes.recipes()
        self.assertGreaterEqual(len(jobs), 19)
        for name, row in jobs.items():
            with self.subTest(name=name):
                self.assertEqual(self.validate(row['block']), 0)

    def test_grind_lift_uses_both_authored_models(self):
        job=model_recipes.recipes()['grind_lifts.jgc']
        self.assertEqual(len(job['specs']),2)
        self.assertNotEqual(job['specs'][0].split(':')[6],job['specs'][1].split(':')[6])
        for spec in job['specs']:
            self.assertNotIn(':far-detail=',spec)
        self.assertEqual(self.validate(job['block']),0)
        with self.assertRaises(ValueError):
            model_recipes.recipe([job['specs'][1]+':far-detail=2'],job['options'])

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Supported original disc not supplied')
    def test_authored_rival_geometry_and_shared_skins(self):
        # PLAY slot 1 ordinary/spray roots from 019cfc. Gang members share
        # one geometry row. Race rows are far ordinary, far spray, near spray.
        triangles = {
            'love_chase': (652,), 'poison_chase': (638,), 'noise_chase': (678,), 'mask_chase': (633,),
            'race01': (943, 1049, 2052), 'race02': (974, 1066, 2023),
            'race03': (724, 836, 1610), 'race04': (838, 942, 1796),
            'race06': (810, 920, 1803), 'race10': (943, 1055, 1997), 'race15': (769, 873, 1666)
        }
        jobs=model_recipes.recipes()
        for name,expected in triangles.items():
            with self.subTest(name=name):
                job=jobs[name+'.jgc']
                plan=self.work/'rival.recipe'
                output=self.work/'rival.jgc'
                plan.write_bytes(job['block'])
                subprocess.run([self.driver,'convert',plan,os.environ['JGR_TEST_GDI'],self.work,output],check=True)
                bank=output.read_bytes()
                h=struct.unpack_from('<4s16I',bank)
                self.assertEqual((h[1],h[2],h[7]),(len(expected),20*len(expected),0))
                for ci,count in enumerate(expected):
                    bone0,bones=struct.unpack_from('<2I',bank,h[8]+48*ci)
                    batches=[]
                    for bone in range(bone0,bone0+bones):
                        first,n=struct.unpack_from('<2I',bank,h[9]+bone*48+40)
                        batches.extend(struct.unpack_from('<2I4H',bank,h[10]+i*16) for i in range(first,first+n))
                    self.assertEqual(sum(row[3]//3 for row in batches),count)
                if len(expected)==1:
                    mask=name=='mask_chase'
                    self.assertEqual(h[6],4 if mask else 3)
                    self.assertEqual({row[4] for row in batches if not row[5]&4},{0,1} if mask else {0})
                    self.assertEqual(sum(row[3]//3 for row in batches if row[4]==1),10 if mask else 0)
                    sheets=[]
                    for i in ((0,2,3) if mask else (0,1,2)):
                        w,height,flags,layout,clut,pixels=struct.unpack_from('<4H2I',bank,h[13]+i*16)
                        self.assertEqual((w,height,flags,layout),(256,256,int(name in ('poison_chase','mask_chase')),0))
                        sheets.append(hashlib.sha256(bank[clut:pixels+w*height]).digest())
                    self.assertEqual(len(set(sheets)),3)

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Supported original disc not supplied')
    def test_soul_uses_original_spinning_sprite_and_health_atlas(self):
        job = model_recipes.recipes()['healthpickups.jgc']
        plan, output = self.work/'pickup.recipe', self.work/'pickup.jgc'
        plan.write_bytes(job['block'])
        subprocess.run([self.driver, 'convert', plan, os.environ['JGR_TEST_GDI'],
                        self.work, output], check=True)
        bank = output.read_bytes()
        header = struct.unpack_from('<4s16I', bank)
        self.assertEqual((header[1], header[6]), (3, 1))
        # The live Dreamcast polygon enables mipmaps on the shared effect atlas.
        # Each 4444 image occupies whole 8x8 swizzle tiles on the PSP.
        width, height, alpha, layout, clut, pixels = struct.unpack_from('<4H2I', bank, header[13])
        self.assertEqual((width, height, alpha, layout, clut), (128, 128, 1, 0x37, pixels))
        self.assertEqual(pixels, header[16])
        self.assertEqual(len(bank) - pixels, sum(2 * max(8, width >> n)**2 for n in range(8)))
        self.assertEqual(len(bank), 50240)
        bone, bones, motion, motions = struct.unpack_from('<4I', bank, header[8]+2*48)
        self.assertEqual((bones, motions), (1, 1))
        first, batches = struct.unpack_from('<2I', bank, header[9]+bone*48+40)
        self.assertEqual(batches, 1)
        vertex, _, verts, indices, texture, flags = struct.unpack_from('<2I4H', bank, header[10]+first*16)
        self.assertEqual((verts, indices, texture), (4, 6, 0))
        # The original Soul's PVR header uses the translucent list, both
        # face orientations, and source alpha / inverse source alpha.
        self.assertEqual((flags & 3, (flags >> 5) & 7, (flags >> 8) & 7), (3, 4, 5))
        coords = {tuple(round(value*255) for value in struct.unpack_from('<2f', bank, header[11]+40*i))
                  for i in range(vertex, vertex+verts)}
        self.assertEqual(coords, {(60,110), (60,255), (167,110), (167,255)})
        frames, channel = struct.unpack_from('<2I', bank, header[14]+motion*8)
        keys, offset = struct.unpack_from('<2I', bank, channel+8)
        self.assertEqual((frames, keys), (29, 29))
        rotation = {struct.unpack_from('<3h', bank, header[15]+offset+6*i) for i in range(keys)}
        self.assertEqual(len(rotation), 29)
        self.assertTrue(all(x==0 and z==0 for x, _, z in rotation))

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Supported original disc not supplied')
    def test_bantam_far_window_preserves_existing_models(self):
        job = model_recipes.recipes()['bantam_openings.jgc']
        self.assertEqual(len(job['specs']), 3)
        data = []
        for count in (2, 3):
            plan, output = self.work/'window.recipe', self.work/'windows.jgc'
            plan.write_bytes(model_recipes.recipe(job['specs'][:count], job['options'])['block'])
            run = subprocess.run([self.driver, 'convert', plan, os.environ['JGR_TEST_GDI'],
                                  self.work, output], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            data.append(output.read_bytes())
        old, new = data
        a, b = [struct.unpack_from('<4s16I', v) for v in data]
        self.assertEqual(b[1:8], (3, 25, 21, 308, 510, 4, 3))
        # Appending LOD must not alter the detailed window, door, their bone
        # ownership, materials, UVs or triangle winding. Texture bytes are
        # shared, so this bank must not duplicate its four textures either.
        for count, offset, stride in ((1, 8, 48), (2, 9, 48), (3, 10, 16), (4, 11, 40), (5, 12, 2)):
            self.assertEqual(old[a[offset]:a[offset]+a[count]*stride],
                             new[b[offset]:b[offset]+a[count]*stride])
        self.assertEqual(old[a[16]:], new[b[16]:])
        # Motion channel offsets relocate; compare the pointed-to keys.
        def motions(blob, head, models):
            result = []
            for ci in range(models):
                _, bones, motion, _ = struct.unpack_from('<4I', blob, head[8]+ci*48)
                frames, channels = struct.unpack_from('<2I', blob, head[14]+motion*8)
                rows = []
                for bone in range(bones):
                    ch = struct.unpack_from('<6I', blob, channels+bone*24)
                    rows.append(tuple(blob[head[15]+off:head[15]+off+n*stride]
                                      for n, off, stride in zip(ch[::2], ch[1::2], (12, 6, 12))))
                result.append((frames, rows))
            return result
        self.assertEqual(motions(old, a, 2), motions(new, b, 2))
        self.assertEqual(motions(new, b, 3)[0], motions(new, b, 3)[2])
        catalog = json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']
        expected = next(row for row in catalog if row['path']=='bantam_openings.jgc')
        self.assertEqual(hashlib.sha256(new).hexdigest(), expected['sha256'])
        self.assertEqual(len(new), expected['bytes'])

    def test_rejects_unread_payload_and_malformed_extents(self):
        recipe = model_recipes.recipe([
            "Example:afs/ENEMY/001_dat.bin:afs/ENEMY/000_txr.bin:0,0,0,0:rawat:1000:1040:1080,1100"])
        original = recipe['block']
        for field, value in ((8, 2), (12, 684), (16, 0xffffffff), (28, 1),
                             (32+608+4*4, 0), (32+608+5*4, 0xffffffff),
                             (32+608+8*4, 0x80000000), (32+608+12*4, 1),
                             (len(original)-4, 0)):
            with self.subTest(field=field):
                bad = bytearray(original)
                struct.pack_into('<I', bad, field, value)
                self.assertEqual(self.validate(bad), 1)
        self.assertEqual(self.validate(original+b'unreferenced payload'), 1)
        self.assertEqual(self.validate(original[:-1]), 1)
        bad = bytearray(original)
        bad[32:32+192] = b'decompile/afs/../secret\0'.ljust(192, b'\0')
        self.assertEqual(self.validate(bad), 1)
        bad = bytearray(original)
        struct.pack_into('<I', bad, 32+592, 0x7fc00000)
        self.assertEqual(self.validate(bad), 1)

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Supported original disc not supplied')
    def test_scratch_failure_reports_stage_before_cleanup(self):
        plan = self.work/'scratch-failure.recipe'
        plan.write_bytes(model_recipes.recipes()['bantam_openings.jgc']['block'])
        missing = self.work/'blocked-cache-directory'
        missing.mkdir()
        (missing/'setup-scratch.tmp').mkdir()
        output = self.work/'scratch-failure.jgc'
        run = subprocess.run([self.driver, 'spill', plan, os.environ['JGR_TEST_GDI'], missing, output],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 8)
        # Every stream shares the spill file, and a directory under its name is
        # refused: the first stream to leave RAM fails, while geometry and
        # motions are assembled. Its own name is never created.
        self.assertRegex(run.stderr, r'Model conversion: assemble geometry and motions \(item 0, errno 22\)')
        self.assertTrue((missing/'setup-scratch.tmp').is_dir())
        self.assertEqual([p.name for p in missing.iterdir()], ['setup-scratch.tmp'])
        catalog=json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())
        size=next(r['bytes'] for r in catalog['files'] if r['path']=='bantam_openings.jgc')
        self.assertLess(output.stat().st_size, size)  # the caller owns this incomplete output stream

    def test_row_mip_selector_keeps_one_texture_file_of_a_job(self):
        row = 'Example:afs/ENEMY/001_dat.bin:afs/ENEMY/000_txr.bin:0,0,0,0:rawat:1000:1040:1080'
        flags_at = model_recipes.HEADER.size+608+8*4
        word = lambda block, at: struct.unpack_from('<I', block, at)[0]
        patched = lambda block, at, value: block[:at]+struct.pack('<I', value)+block[at+4:]
        plain = model_recipes.recipe([row+':tex=1'], {'shared-cast': 1})['block']
        kept = model_recipes.recipe([row+':tex=1:texcap=128:texmips=indexed'], {'shared-cast': 1})['block']
        self.assertEqual(word(plain, flags_at)&(2048|4096), 0)
        self.assertEqual(word(kept, flags_at), word(plain, flags_at)|2048)
        self.assertEqual(self.validate(plain), 0)
        self.assertEqual(self.validate(kept), 0)
        # reduced: the same switch, with more colours merged into one palette
        reduced = model_recipes.recipe([row+':tex=1:texmips=reduced'], {'shared-cast': 1})['block']
        self.assertEqual(word(reduced, flags_at), word(plain, flags_at)|2048|4096)
        self.assertEqual(self.validate(reduced), 0)
        stage = row+':texbinding=1,8c010000,1,0,0,4'
        for options, spec in (({}, row+':texmips=direct'), ({}, row+':texmips=1'),
                              ({'authored-mips': 1}, row+':texmips=indexed'), ({}, stage+':texmips=indexed'),
                              ({'authored-mips': 1}, row+':texmips=reduced'), ({}, stage+':texmips=reduced')):
            with self.subTest(spec=spec, options=options), self.assertRaises(ValueError):
                model_recipes.recipe([spec], options)
        # The installer's own validation refuses the row switch beside the
        # job's switch, for a stage pack's pictures, its reduced mode without
        # the switch, and any unknown bit.
        self.assertNotEqual(self.validate(patched(plain, flags_at, word(plain, flags_at)|4096)), 0)
        self.assertNotEqual(self.validate(patched(kept, flags_at, word(kept, flags_at)|8192)), 0)
        job = model_recipes.recipe([row+':tex=1'], {'authored-mips': 1})['block']
        self.assertEqual(self.validate(job), 0)
        self.assertNotEqual(self.validate(patched(job, flags_at, word(job, flags_at)|2048)), 0)
        pack = model_recipes.recipe([stage])['block']
        self.assertEqual(self.validate(pack), 0)
        self.assertNotEqual(self.validate(patched(pack, flags_at, word(pack, flags_at)|2048)), 0)

    def test_police_vehicle_rows_keep_their_picture_levels(self):
        # 0acc7c: one mip-mapped picture (the texture file's second) for the
        # Benz, detailed and distant. 07fd8c: the patrol car's two pictures
        # (list 1b8d20). 083314: the bike's two (list 1b8f90), the first with
        # more colours than one palette holds at its 256-wide base. No other
        # cast row takes the switch.
        jobs = model_recipes.recipes()
        rows = {26: ('PatCar', {'material=1', 'texcap=128', 'texmips=indexed'}),
                34: ('Bike', {'texmips=reduced'}),
                36: ('Benz', {'tex=1', 'material=1', 'texcap=128', 'texmips=indexed'}),
                68: ('PatCarLow', {'material=1', 'texcap=128', 'texmips=indexed'}),
                69: ('BikeLow', {'texmips=reduced'}),
                71: ('BenzLow', {'tex=1', 'material=1', 'texcap=128', 'texmips=indexed'})}
        for name in ('chars.jgc', 'chars_compact.jgc', 'playerlight.bin'):
            specs = jobs[name]['specs']
            kept = [i for i, spec in enumerate(specs) if ':texmips=' in spec]
            self.assertEqual(kept, sorted(rows), name)
            for i, (label, expected) in rows.items():
                options = specs[i].split(':')
                self.assertEqual(options[0], label)
                self.assertTrue(expected <= set(options), specs[i])
                # the bike keeps its picture's full width
                self.assertEqual('texcap=128' in options, 'texcap=128' in expected, specs[i])
        # The parked car, van and Benz: every picture of their bank, by the
        # job's own switch, as indices.
        parked = jobs['policevehicles.jgc']
        self.assertEqual(parked['options'], {'source-material': '1', 'authored-mips': 'indexed'})
        self.assertEqual(struct.unpack_from('<I', parked['block'], 24)[0]&(65536|131072), 65536|131072)
        self.assertFalse(any(':texmips=' in spec for spec in parked['specs']))

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'), 'Supported original disc not supplied')
    def test_cast_and_lighting_share_geometry_with_exact_output(self):
        plan = self.work/'cast-pair.recipe'
        recipes = model_recipes.recipes()
        plan.write_bytes(recipes['chars.jgc']['block'])
        outputs = [self.work/'paired-chars.jgc', self.work/'paired-playerlight.bin']
        run = subprocess.run([self.driver, 'convert', plan, os.environ['JGR_TEST_GDI'],
                              self.work, *outputs], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        catalog = {r['path']: r for r in json.loads((ROOT/'tools/portable/asset_catalog.json').read_text())['files']}
        for name, output in zip(('chars.jgc', 'playerlight.bin'), outputs):
            data = output.read_bytes()
            self.assertEqual(len(data), catalog[name]['bytes'], name)
            self.assertEqual(hashlib.sha256(data).hexdigest(), catalog[name]['sha256'], name)
        self.assertFalse(list(self.work.glob('jgc-setup-*.tmp')))

    def test_no_copied_texture_maps_or_unsupported_modifiers(self):
        row = 'Example:afs/ENEMY/001_dat.bin:afs/ENEMY/000_txr.bin:0,0,0,0:rawat:1000:1040:1080'
        for suffix in (':texmap=0,1,2', ':cull=front', ':alpha=5', ':lighting=3', ':blend=1,8'):
            with self.subTest(suffix=suffix), self.assertRaises(ValueError):
                model_recipes.recipe([row+suffix])
        with self.assertRaises(ValueError):
            model_recipes.recipe([row], {'baked-light': 'profile'})

    @unittest.skipUnless(all(os.environ.get(k) for k in ('JGR_TEST_GDI', 'JGR_TEST_SOURCE_TREE', 'JGR_TEST_ASSETS')),
                         'Private GDI, fresh source tree and expected asset pack not supplied')
    def test_native_gdi_catalog_parity(self):
        recipes = model_recipes.recipes(Path(os.environ['JGR_TEST_SOURCE_TREE']))
        public = model_recipes.recipes()
        self.assertEqual({k:v['block'] for k,v in recipes.items()}, {k:v['block'] for k,v in public.items()})
        required = {f'people{stage}{suffix}.jgc' for stage in (1, 2, 3, 5) for suffix in ('', '_compact')} | {'record_book.jgc'}
        self.assertTrue(required <= set(recipes))
        results = []
        for name, recipe in recipes.items():
            with self.subTest(name=name):
                plan, output = self.work/(name+'.recipe'), self.work/name
                plan.write_bytes(recipe['block'])
                run = subprocess.run([self.driver, 'convert', plan, os.environ['JGR_TEST_GDI'], self.work, output],
                                     capture_output=True, text=True)
                self.assertEqual(run.returncode, 0, run.stderr)
                data = output.read_bytes()
                expected = (Path(os.environ['JGR_TEST_ASSETS'])/name).read_bytes()
                self.assertEqual(data, expected)
                self.assertFalse(list(self.work.glob('jgc-setup-*.tmp')))
                results.append({'path': name, 'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest(),
                                'recipe_sha256': hashlib.sha256(recipe['block']).hexdigest(),
                                'recipe_bytes': len(recipe['block'])})
        report = os.environ.get('JGR_MODEL_CATALOG_REPORT')
        if report:
            output = Path(report)
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_text(json.dumps({'kind': 'native-gdi-final-catalog-parity', 'cases': results}, indent=2)+'\n')

    @unittest.skipUnless(all(os.environ.get(k) for k in ('JGR_TEST_GDI', 'JGR_TEST_SOURCE_TREE')),
                         'Private original input not supplied')
    def test_source_baked_light_profile(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location('light_reference', ROOT/'decompile/tools/baked_light.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        data = (Path(os.environ['JGR_TEST_SOURCE_TREE'])/'decompile/extracted/1ST_READ.BIN').read_bytes()
        profile = module.profile_from_executable(data)
        expected = struct.pack('<11d6I', *profile['direction'], profile['diffuse'], profile['ambient'],
                               *profile['rgb'], *profile['cel_direction'],
                               *profile['cel_colors'][0], *profile['cel_colors'][1])
        run = subprocess.run([self.driver, 'lights', os.environ['JGR_TEST_GDI']], capture_output=True)
        self.assertEqual(run.returncode, 0)
        self.assertEqual(run.stdout, expected)


if __name__ == '__main__':
    unittest.main()
