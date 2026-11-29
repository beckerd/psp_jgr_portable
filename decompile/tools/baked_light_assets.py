#!/usr/bin/env python3
"""Rebuild unlit Shibuya placements and restore skaters' source materials.

The normal source conversion writes the original colors directly. This
utility can also restore older shared banks without touching their geometry.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from baked_asset_colors import restore_source_colors
from jgc_lod import lod_models
from jgc_compact import compact
from character_roster import archive

ROOT=Path(__file__).resolve().parents[2]
DEC=ROOT/'decompile'


def build(characters_only=False):
    assets={}
    if not characters_only:
        with tempfile.TemporaryDirectory(prefix='jgr-placement-') as tmp:
            stage=Path(tmp)/'stage.jgs'
            subprocess.run([sys.executable,'tools/jgs_convert.py','afs/STAGE1/000_st1dat.bin',
                '0x8cb00000',str(stage),'--layout=stage1_layout.json',
                '--texmap=stage1_texmap_static.json','--maxedge=120','--nolight=1'],
                cwd=DEC,check=True,stdout=subprocess.PIPE)
            assets['stage1.jgs']=stage.read_bytes()
    shared=(ROOT/'psp/chars.jgc').read_bytes()
    lighting=(ROOT/'psp/playerlight.bin').read_bytes()
    models=set()
    specs=[row for row in (DEC/'chars_spec.txt').read_text().splitlines() if row and not row.startswith('#')]
    for model,row in enumerate(specs):
        name,source=row.split(':')[:2]
        with (DEC/source).open('rb') as f:
            if f.read(4)==b'PLAY' or name in ('Rival1','Rival2','Rival3'):
                models.add(model)
    models.update(far for near,far in lod_models(shared).items() if near in models)
    assets['chars.jgc']=restore_source_colors(shared,lighting,models)
    assets['chars_compact.jgc']=compact(assets['chars.jgc'])
    assets['chars_roster.bin']=archive(assets['chars_compact.jgc'],lighting)
    return assets


def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--check',action='store_true')
    ap.add_argument('--characters-only',action='store_true',help='leave stage placement exports untouched')
    args=ap.parse_args()
    assets=build(args.characters_only);rows=[]
    for name,data in assets.items():
        path=ROOT/'psp'/name
        if args.check:assert path.read_bytes()==data,name
        else:path.write_bytes(data)
        rows.append(dict(path=name,bytes=len(data),sha256=hashlib.sha256(data).hexdigest()))
    if not args.check:
        path=ROOT/'psp/playerlight.json';info=json.loads(path.read_text())
        info['shared_bank_sha256']=hashlib.sha256(assets['chars.jgc']).hexdigest()
        path.write_text(json.dumps(info,indent=2)+'\n')
    print(json.dumps(rows,indent=2))


if __name__=='__main__':main()
