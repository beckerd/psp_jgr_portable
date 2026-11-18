#!/usr/bin/env python3
"""Build an isolated native PSP converter test, without source game inputs."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from build_device_setup import setup_sources

def build(out,sdk):
    root=Path(__file__).resolve().parents[2];out.mkdir(parents=True,exist_ok=True)
    stems=('portable_startup_cache','portable_startup_warning','portable_copy_worker','portable_assets','portable_disc','portable_convert','portable_resources','portable_misc','portable_shadow_proxy_bake','portable_hardware',
           'portable_mission_convert','portable_tables','portable_tables_cached','portable_mission_cast','portable_scene_convert','portable_graffiti_convert','portable_grind_convert','portable_roster_convert','portable_bubble','portable_people_convert','portable_install','portable_indexed','portable_models','portable_models_jobs','portable_models_colors','portable_models_pack',
           'portable_world_convert','portable_stage','portable_stage_pack','portable_stage_derived','portable_stage_props','portable_scratch')
    stems+=tuple(p.stem for p in sorted((root/'psp/src').glob('portable_replay*.c')))
    _,setup_files,_=setup_sources(root/'psp')
    for name in setup_files:
        path=root/'psp/src'/name
        if path.suffix!='.c' or path.stem in stems:shutil.copyfile(path,out/name)
    shutil.copyfile(Path(__file__).with_name('install_probe.c'),out/'probe.c')
    objects=' '.join(s+'.o' for s in stems if s!='portable_assets')
    (out/'Makefile').write_text('TARGET = install-proof\n.DEFAULT_GOAL := all\nOBJS = probe.o '+objects+'''
CFLAGS = -O2 -G0 -std=gnu99 -Wall -Wextra -ffp-contract=off
LDFLAGS = -Wl,--wrap=sceIoDevctl
LIBS = -lm -lpsppower
PSP_LARGE_MEMORY = 0
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = JGR Native Setup Proof
PARAM.SFO EBOOT.PBP: Makefile
include $(PSPSDK)/lib/build.mak
''')
    env=dict(os.environ);env['PATH']=str(sdk/'bin')+os.pathsep+env['PATH']
    env['PSPDEV']=str(sdk);env['PSPSDK']=str(sdk/'psp/sdk')
    subprocess.run(['make','-j2'],cwd=out,env=env,check=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out',type=Path,required=True)
    p.add_argument('--pspdev',type=Path,default=Path.home()/'pspdev')
    a=p.parse_args();build(a.out.resolve(),a.pspdev.resolve())
