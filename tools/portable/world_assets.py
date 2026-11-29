#!/usr/bin/env python3
"""Source-table recipes for live city prop and sector banks."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ZONES={1:(0x8c174424,0x8c105e3c,63,0x8c175b20),2:(0x8c17b58c,0x8c107cc8,114,0x8c17e3c8),
       3:(0x8c176e18,0x8c1bc6c0,46,0x8c177cac),5:(0x8c1fbadc,0x8c204140,71,0x8c1fbd1c),
       6:(0x8c201604,0x8c20b650,81,0x8c20188c)}
# The two initial contact tables passed to original 090ff0 by each stage.
COLLIDERS={1:((0x8c107ae8,18),(0x8c107b30,18)),2:((0x8c10a5a0,1),),
           3:((0x8c1bc91c,13),(0x8c1bc950,13)),5:((0x8c204440,17),(0x8c204484,17)),
           6:((0x8c20b98c,17),(0x8c20b9d0,17))}

# Set-object constructors 030af8, 038ee8, 048938, 0f4ab0 and 0f5948.
# Kogane passes a constant zero. The others test the indexed word for nonzero.
ROCK_FLAGS={1:0x8c107c50,2:0,3:0x8c1bc9f0,5:0x8c204594,6:0x8c20bae0}
SPRING=(0x8c0917c0,0x8c0917c8,0x8c091970,0x8c091624,0x8c091968)
ROOT=Path(__file__).resolve().parents[2]


def parked_motion(tree, output):
    sys.path.insert(0,str(ROOT/'decompile/tools'))
    from jgs_setobj import placements
    exe=(tree/'decompile/extracted/1ST_READ.BIN').read_bytes()
    def word(address):
        return struct.unpack_from('<I',exe,address-0x8c010000)[0]
    data=bytearray(struct.pack('<4s5I',b'PMO1',*map(word,SPRING)))
    with tempfile.TemporaryDirectory() as tmp:
        bank=Path(tmp)/'intact.sob'
        for stage in range(1,7):
            counts=[0]*18
            flags=0
            if stage in COLLIDERS:
                table,types=COLLIDERS[stage][0]
                # Count exactly the faces the existing SOB serializer emits
                # for the first (intact) root. The alternate tree follows it.
                subprocess.run([sys.executable,str(ROOT/'decompile/tools/jgs_collision.py'),
                                f'afs/STAGE{stage}/000_st{stage}dat.bin',str(Path(tmp)/'scratch.col'),
                                f'--setobj={bank}:{table:x},{types}'],cwd=tree/'decompile',check=True)
                buf=bank.read_bytes()
                if struct.unpack_from('<4sI',buf)!=(b'SOB1',types):
                    raise ValueError('Invalid intact collision bank')
                pos=8
                for kind in range(types):
                    count=struct.unpack_from('<I',buf,pos)[0]
                    counts[kind]=count
                    pos+=4+count*44
                    if ROCK_FLAGS[stage] and word(ROCK_FLAGS[stage]+4*kind):
                        flags|=1<<kind
                if pos!=len(buf):
                    raise ValueError('Invalid intact triangle table')
            data.extend(struct.pack('<I18H',flags,*counts))
    sources=json.loads((ROOT/'tools/portable/mission_sets.json').read_text())['files']
    rotations=[]
    for bank in range(64):
        row=sources[f'set{bank}_obj.bin']
        if not row['arguments']:  # legacy JMSb bank with empty SOB1
            continue
        sectors=int(row['arguments'][1])
        for subset,records in enumerate(placements((tree/row['source']).read_bytes(),sectors)):
            for ordinal,(_,_,_,_,_,pitch,_,roll) in enumerate(records):
                if pitch or roll:
                    rotations.append(struct.pack('<BBHii',bank,subset,ordinal,pitch,roll))
    data.extend(struct.pack('<I',len(rotations)))
    output.write_bytes(data+b''.join(rotations))


def build(tree,stage):
    sys.path.insert(0,str(tree/'decompile/tools'))
    from audit_setobjs import SPECS
    dat,texmap,count,near,far,texture,fixed=SPECS[stage]
    def run(script,*args):
        subprocess.run([sys.executable,'tools/'+script,*map(str,args)],cwd=tree/'decompile',check=True)
    out='../psp/'
    roots=(['--roots='+','.join([f'{near:x}']*count+[f'{far:x}']*count),
            '--roottexlists='+','.join([str(texture)]*(count*2))] if fixed else
           [f'--roottable={near}',f'--appendroottable={far}',f'--rootcount={count}',
            f'--roottextable={texture}',f'--appendroottextable={texture}'])
    run('jgs_convert.py','afs/'+dat,'8cb00000',out+f'stage{stage}_obj.jgs',f'--texmap={texmap}',*roots)
    if stage==5:
        # Type16's retained unused legacy slot predates the fallback provenance
        # bit. Preserve its shipping flags; pixels and geometry are untouched.
        bank=tree/'psp/stage5_obj.jgs';data=bytearray(bank.read_bytes())
        oo,ob=struct.unpack_from('<2I',data,28)
        for object_id in (16,33):
            first,batches=struct.unpack_from('<2I',data,oo+object_id*32+16)
            for index in range(first,first+batches):
                at=ob+index*16+14;flags=struct.unpack_from('<H',data,at)[0]
                struct.pack_into('<H',data,at,flags&~16)
        bank.write_bytes(data)
    recipe=':'.join(f'{table:x},{count}' for table,count in COLLIDERS[stage])
    run('jgs_collision.py','afs/'+dat,str(tree/'psp'/f'set-collider-scratch-{stage}.col'),
        '--setobj='+out+f'stage{stage}.sob:'+recipe)
    (tree/'psp'/f'set-collider-scratch-{stage}.col').unlink()
    neighbor,zone,count,counts=ZONES[stage]
    run('jgs_zones.py','afs/'+dat,'extracted/1ST_READ.BIN',f'{neighbor:x}',f'{zone:x}',count,out+f'zones{stage}.bin',f'{counts:x}')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tree',type=Path,required=True)
    which=parser.add_mutually_exclusive_group(required=True)
    which.add_argument('--stage',type=int,choices=ZONES)
    which.add_argument('--parked-motion',type=Path,metavar='OUTPUT')
    args=parser.parse_args()
    if args.parked_motion:
        parked_motion(args.tree.resolve(),args.parked_motion)
    else:
        build(args.tree.resolve(),args.stage)

if __name__=='__main__':main()
