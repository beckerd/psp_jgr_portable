"""Recover skater vertex colors from the matching source-material sidecar."""
import struct
from jgc_lod import header


def restore_source_colors(bank, lighting, models):
    if bank[:4] != b'JGC2' or lighting[:4] != b'PLT1':
        raise ValueError('Expected a JGC2 model bank and its PLT1 sidecar')
    h = header(bank)
    count, characters, geometry, stride = struct.unpack_from('<4I', lighting, 4)
    if (count, characters, stride) != (h[3], h[0], 20) or len(lighting) != 20 + 20 * count:
        raise ValueError('Lighting sidecar layout does not match model bank')
    digest = 2166136261
    for i, value in enumerate(bank[h[10]:h[10] + count * 28]):
        if not 8 <= i % 28 < 12:
            digest = ((digest ^ value) * 16777619) & 0xffffffff
    if digest != geometry:
        raise ValueError('Lighting sidecar geometry does not match model bank')
    result = bytearray(bank)
    for model in models:
        first, count = struct.unpack_from('<2I', bank, h[7] + 48 * model)
        for bone in range(first, first + count):
            start, batches = struct.unpack_from('<2I', bank, h[8] + 48 * bone + 40)
            for batch in range(start, start + batches):
                vertex, _, vertices = struct.unpack_from('<IIH', bank, h[9] + 16 * batch)
                for i in range(vertex, vertex + vertices):
                    target, source = h[10] + 28 * i + 8, 20 + 20 * i + 12
                    result[target:target + 4] = lighting[source:source + 4]
    return bytes(result)
