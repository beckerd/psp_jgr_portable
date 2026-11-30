#!/usr/bin/env python3
"""Shared effect atlas for 0db430 health pickups and 0db038 Graffiti Souls."""
from pathlib import Path
import struct
import subprocess
import sys
from ninjalib import swizzle8
from stage_mips import decode_mip
import numpy as np

ROOT = Path(__file__).resolve().parents[2]

def pack_effect_atlas(out, texture):
    """Keep the shared atlas UVs and pack the original 128-through-1 mip levels."""
    bank = bytearray(out.read_bytes())
    header = struct.unpack_from('<4s16I', bank)
    directory, pixels = header[13], header[16]
    assert header[6] == 1 and struct.unpack_from('<4H', bank, directory) == (128, 128, 1, 0)
    length, color, layout, _, width, height = struct.unpack_from('<IBBHHH', texture, 4)
    assert texture[:4] == b'PVRT' and (color, layout, width, height) == (2, 4, 256, 256)
    assert len(texture) >= 8 + length
    del bank[pixels:]
    struct.pack_into('<4H2I', bank, directory, 128, 128, 1, 0x37, pixels, pixels)
    for level in range(1, 9):
        size = width >> level
        stride = max(size, 8)
        tile = np.zeros((stride, stride), dtype='<u2')
        if size == 1:
            # VQ stores its 1x1 in the bottom-right lane of the first index.
            index = texture[16 + 256*8]
            value, = struct.unpack_from('<H', texture, 16 + index*8 + 6)
            tile[0, 0] = (value & 0xf0f0) | ((value & 15) << 8) | ((value >> 8) & 15)
        else:
            rgba = np.asarray(decode_mip(texture, level), dtype=np.uint16) >> 4
            tile[:size, :size] = rgba[..., 0] | rgba[..., 1] << 4 | rgba[..., 2] << 8 | rgba[..., 3] << 12
        bank.extend(swizzle8(tile.tobytes(), 2*stride, stride))
    out.write_bytes(bank)

def bake(out):
    exe = (ROOT/'decompile/extracted/1ST_READ.BIN').read_bytes()
    txr = (ROOT/'decompile/afs/PLAYER/017_player_effect_txr.bin').read_bytes()
    u = lambda offset: struct.unpack_from('<I',txr,offset)[0]
    assert txr[:4] == b'EFTX'
    lists={};offset=u(4)
    while u(offset):
        lists[u(offset)]=u(offset+4);offset+=8
    rows = []
    for name, slot, root, motion in (
        ('HealthSmall', 40, 0x8c8e251c, 0x8c8ed6e8),
        ('HealthLarge', 18, 0x8c8e200c, 0x8c8ed620),
        ('GraffitiSoul', 19, 0x8c8e71fc, 0x8c8ed7b0),
    ):
        assert struct.unpack_from('<I', exe, 0x182fe8-0x10000+slot*4)[0] == root
        assert struct.unpack_from('<I', exe, 0x18308c-0x10000+slot*4)[0] == motion
        # 0c7ea8 chooses an EFTX slot. All three are
        # one-entry lists pointing to the shared first PVR atlas.
        texlist=u(u(12)+slot*4)
        assert u(texlist+4)==1 and u(lists[texlist])==txr.find(b'GBIX')
        # The soul spins a single textured quad. Its mode-1 draw keeps
        # both orientations of the original transparent strip.
        cull = ':cull=none' if slot == 19 else ''
        rows.append(f'{name}:afs/PLAYER/016_player_effect_dat.bin:afs/PLAYER/017_player_effect_txr.bin:0,0,0,0:rawat:8c8e1000:{root:x}:{motion:x}:tex=0:lighting=1{cull}')
    subprocess.run([sys.executable, 'tools/jgc_convert.py', str(out),
        '--nolight=1', '--source-material=1', '--source-environment=1', *rows],
        cwd=ROOT/'decompile', check=True)
    gbix = u(lists[texlist])
    pvr = gbix + 8 + u(gbix + 4)
    pack_effect_atlas(out, txr[pvr:pvr + 8 + u(pvr + 4)])

if __name__ == '__main__':
    bake(ROOT/'psp/healthpickups.jgc')
