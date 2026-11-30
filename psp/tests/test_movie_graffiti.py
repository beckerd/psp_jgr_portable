"""Movie/result graffiti: actual prepared preflight, loader and draw bindings."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]

def function(source,name):
    start=source.index(name);start=source.rfind('\n',0,start)+1
    brace=source.index('{',start);depth=1;end=brace+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'

class MovieGraffiti(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        supplied=os.environ.get('JGR_TEST_ASSETS')
        if not supplied:raise unittest.SkipTest('Set JGR_TEST_ASSETS to prepared assets')
        cls.assets=Path(supplied).resolve();cls.temp=tempfile.TemporaryDirectory(prefix='jgr-movie-graffiti-')
        cls.work=Path(cls.temp.name);cls.exe=cls.build(cls.work/'current',ROOT/'psp/src')
        # Every fixture owns only its links and malformed replacements. The
        # current installation and player save files are never modified.
        cls.fixture=cls.work/'assets';cls.fixture.mkdir();(cls.fixture/'grf').mkdir()
        for path in cls.assets.iterdir():
            if path.name!='grf':(cls.fixture/path.name).symlink_to(path,target_is_directory=path.is_dir())
        for path in (cls.assets/'grf').iterdir():(cls.fixture/'grf'/path.name).symlink_to(path)
    @classmethod
    def tearDownClass(cls):cls.temp.cleanup()
    @classmethod
    def build(cls,work,source):
        work.mkdir();text=(source/'endingplay.c').read_text()
        # Compile complete production function bodies, like the existing
        # asset-format harness; unrelated audio/GPU services are C adapters.
        selected=['static unsigned char *read_image(', 'static void release_movie(']
        if 'static void movie_registered_materials(' in text:
            selected.append('static void movie_registered_materials(')
        selected+=['static int load_movie(', 'void endingplay_draw_movie(']
        (work/'movie_graffiti_runtime.inc').write_text('\n'.join(function(text,n) for n in selected))
        renderer=(source/'charanim.c').read_text()
        material='void chars_prepare_movie_materials('
        (work/'movie_material_runtime.inc').write_text(('#define CHECK_MOVIE_MATERIALS\n'+
            next(s for s in renderer.splitlines() if s.endswith('} SkinVert;'))+'\n'+
            function(renderer,material)) if material in renderer else '')
        for name in ('movie_assets_check.h','ending_assets_check.h'):
            shutil.copyfile(source/name,work/name)
        exe=work/'probe'
        shadow=['psp/src/movie_shadow.c'] if 'movie_shadow_frame(' in text else ['-DJGR_MOVIE_GRAFFITI_LEGACY_SHADOW']
        command=['cc','-std=gnu99','-O1','-g','-ffp-contract=off','-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections',
                 '-DJGR_PORTABLE_ASSETS=1','-DJGR_DIAGNOSTICS=0',
                 '-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)',
                 '-I'+str(work),'-Ipsp/src','-Ipsp/tests/stubs','-Ipsp/tests/render_stubs',
                 'psp/tests/movie_graffiti.c','psp/src/graffiti_library.c','-DJGR_TEST_GRAFFITI_WRITEBACK','psp/src/movie.c','psp/src/scene.c','psp/src/charpose.c',*shadow,
                 'psp/src/source_data_ptr_movie_tables.c','psp/src/source_data_pointers.c','psp/src/source_data_io.c',
                 '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)]
        result=subprocess.run(command,cwd=ROOT,capture_output=True,text=True)
        if result.returncode:raise RuntimeError(result.stdout+result.stderr)
        return exe
    def probe(self,*args,fixture=False,exe=None):
        result=subprocess.run([str(exe or self.exe),*map(str,args)],cwd=self.fixture if fixture else self.assets,
                              capture_output=True,text=True,timeout=120)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr);return result.stdout
    def test_all_current_selected_sets_and_movie_ending_loads(self):
        print(self.probe('all'),end='')
    def test_saved_custom_art_preflights_and_binds_in_movie_and_ending(self):
        self.probe('custom',fixture=True)
    def test_invalid_selection_rejected_before_and_during_load(self):
        for index in (34,255):
            with self.subTest(index=index):
                self.probe('preflight',index,0);self.probe('load_failure',index)
    def test_wrong_and_truncated_large_assets_rejected(self):
        target=self.fixture/'grf/l00.bin';good=(self.assets/'grf/l00.bin').read_bytes();self.assertEqual(len(good),65536)
        for size in (0,1,65534,65535,65537,131072):
            with self.subTest(size=size):
                target.unlink();target.write_bytes((good*3)[:size])
                self.probe('preflight',0,0,fixture=True);self.probe('load_failure',0,fixture=True)
        target.unlink();self.probe('preflight',0,0,fixture=True);self.probe('load_failure',0,fixture=True)
        target.symlink_to(self.assets/'grf/l00.bin')
    def test_ending_checks_actual_movie_voice_files_with_valid_aliases(self):
        # endingplay uses audio_load_movie_voice for both movie25 and26.
        # Unused endingvoice aliases must not hide a missing/truncated file
        # at the path playback opens after the earned result is retired.
        for reference in (3,144,145,146):
            name=f'movievoice{reference:03}.adx';target=self.fixture/name
            good=(self.assets/name).read_bytes()
            alias=self.fixture/f'endingvoice{reference:03}.adx'
            self.assertEqual(alias.read_bytes(),good)
            try:
                target.unlink()
                with self.subTest(reference=reference,defect='missing'):
                    self.probe('ending_preflight',0,fixture=True)
                target.write_bytes(good[:-1])
                with self.subTest(reference=reference,defect='truncated'):
                    self.probe('ending_preflight',0,fixture=True)
                self.assertEqual(alias.read_bytes(),good)
            finally:
                if target.exists():target.unlink()
                target.symlink_to(self.assets/name)
            self.probe('ending_preflight',1,fixture=True)
    def test_prior_runtime_rejects_valid_normalized_large_asset(self):
        before=os.environ.get('JGR_TEST_MOVIE_BEFORE')
        if not before:self.skipTest('Optional before-source directory proves the original failure')
        exe=self.build(self.work/'before',Path(before).resolve())
        print(self.probe('preflight',0,0,exe=exe),end='')
        print(self.probe('load_failure',0,exe=exe),end='')

if __name__=='__main__':unittest.main()
