"""Compare Grind Square's prepared sign and lift mip texels with the original US disc."""
import os
from pathlib import Path
import struct
import unittest

from disc import Disc


def source_textures(exe, bank, kinds):
    def word(address):
        return struct.unpack_from('<I', exe, address - 0x8c010000)[0]

    lists = {}
    entry = 0x8c219698
    while word(entry):
        key, pointers = word(entry), word(entry + 4)
        lists[key] = [word(pointers + 4*i) for i in range(word(key + 4))]
        entry += 8

    images = set()
    for kind in kinds:
        tables = (0x8c20b40c,) if kind == 19 else (0x8c20b40c, 0x8c20b52c)
        for table in tables:
            images.update(lists[word(table + 4*kind)])
    for address in sorted(images):
        gbix = address - 0x8c800000
        assert bank[gbix:gbix + 4] == b'GBIX'
        offset = gbix + 8 + struct.unpack_from('<I', bank, gbix + 4)[0]
        assert bank[offset:offset + 4] == b'PVRT'
        size, color, layout, _, width, height = struct.unpack_from('<IBBHHH', bank, offset + 4)
        yield color, layout, width, height, bank[offset + 16:offset + 8 + size]


def morton(x, y):
    address = 0
    for bit in range(max(x, y).bit_length()):
        address |= ((y >> bit) & 1) << (2 * bit)
        address |= ((x >> bit) & 1) << (2 * bit + 1)
    return address


def disc_pixels(layout, width, pixels, size):
    smaller = tuple(1 << bit for bit in range(size.bit_length() - 1))
    if layout == 0x12:
        # DMA-aligned, uncompressed PVR. Three 16-bit words precede the 1x1.
        first = 6 + 2 * sum(n*n for n in smaller)
        return [struct.unpack_from('<H', pixels, first + 2*morton(x, y))[0]
                for y in range(size) for x in range(size)]
    assert layout == 4 or (layout == 0x11 and width == 32)
    entries = 256 if layout == 4 else 64
    first = 8*entries + sum(max(1, n*n//4) for n in smaller)
    result = []
    for y in range(size):
        for x in range(size):
            block = pixels[first + morton(x//2, y//2)]
            lane = 3 if size == 1 else 2*(x % 2) + y % 2
            result.append(struct.unpack_from('<H', pixels, block*8 + lane*2)[0])
    return result


def psp_to_pvr(pixel, color):
    # The two machines store red and blue at opposite ends of the color field.
    blue_shift, red_mask = ((10, 31), (11, 31), (8, 15))[color]
    middle = pixel & ~(red_mask | (red_mask << blue_shift))
    return middle | (pixel & red_mask) << blue_shift | (pixel >> blue_shift & red_mask)


@unittest.skipUnless(os.environ.get('JGR_TEST_GDI') and os.environ.get('JGR_TEST_ASSETS'),
                     'Original disc and prepared assets required')
class GrindPropMips(unittest.TestCase):
    def test_every_bound_level_matches_the_disc(self):
        with Disc(Path(os.environ['JGR_TEST_GDI'])) as disc:
            file = disc.entry('1ST_READ.BIN')
            exe = disc.extent(file.lba, file.size)
            file = disc.entry('JETRADIO/STAGE6.AFS')
            offset, size = struct.unpack_from('<II', disc.extent(file.lba, 24), 16)
            skip = offset % 2048
            bank = disc.extent(file.lba + offset//2048, size + skip)[skip:]

        signs = (12, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 26, 27, 28, 29, 30, 31, 32, 33)
        for name, kinds, expected in [('grind_signs.jgc', signs, 12), ('grind_lifts.jgc', (10,), 2)]:
            data = (Path(os.environ['JGR_TEST_ASSETS']) / name).read_bytes()
            header = struct.unpack_from('<4s16I', data)
            originals = list(source_textures(exe, bank, kinds))
            self.assertEqual(len(originals), header[6])
            matched = 0
            for index, (color, layout, width, height, pixels) in enumerate(originals):
                with self.subTest(bank=name, texture=index):
                    w, h, _, tag, clut, start = struct.unpack_from('<4H2I', data, header[13] + 16*index)
                    if layout not in (2, 4, 0x11, 0x12):
                        self.assertEqual(tag, 0)
                        continue
                    self.assertEqual((w, h), (width, height))
                    levels = min(7, width.bit_length() - 1)
                    indexed = name == "grind_lifts.jgc"
                    self.assertEqual(tag, (color + 1) << 4 | levels | (0x40 if indexed else 0))
                    palette = struct.unpack_from(f'<{(start-clut)//2}H',data,clut) if indexed else None
                    for level in range(levels + 1):
                        size = width >> level
                        tile_width = 16 if indexed else 8
                        stride = max(size, tile_width)
                        actual = []
                        for y in range(size):
                            for x in range(size):
                                tile = (y//8)*(stride//tile_width) + x//tile_width
                                offset = start + 128*tile + 16*(y % 8)
                                pixel = (palette[data[offset+x%16]] if indexed else
                                         struct.unpack_from('<H', data, offset+2*(x%8))[0])
                                actual.append(psp_to_pvr(pixel, color))
                        self.assertEqual(actual, disc_pixels(layout, width, pixels, size), f'{name} #{index} {size}x{size}')
                        start += (1 if indexed else 2) * stride * max(8, size)
                    matched += 1
            self.assertEqual(matched, expected)
