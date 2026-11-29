"""Read model texture selections from the executable or original PTEX bank."""
from pathlib import Path
import struct


def resolve_texture_binding(binding, texture, executable_path=Path('extracted/1ST_READ.BIN')):
    """Resolve a pointer array, inline NJS_TEXLIST or array of PLAY skin lists."""
    try:
        fields = binding.split(',')
        if len(fields) != 6:
            raise ValueError
        kind, base, array, packed, texture_base, mode = (
            int(value, 10 if index in (0, 5) else 16)
            for index, value in enumerate(fields))
    except (AttributeError, TypeError, ValueError):
        raise ValueError('Invalid source texture binding fields') from None
    if ((kind, mode) not in ((1, 2), (1, 3), (3, 5)) or
            any(value < 0 or value > 0xffffffff for value in (base, array, packed, texture_base))):
        raise ValueError('Unsupported source texture binding reader')
    if mode == 2 and (array or not packed or packed > 0xffffffff - 8):
        raise ValueError('Invalid inline texture list')
    if mode == 5 and (base or texture_base or not array):
        raise ValueError('Invalid PTEX skin list')
    image = texture if kind == 3 else Path(executable_path).read_bytes()

    def word(address):
        offset = address - base
        if offset < 0 or offset + 4 > len(image) or address > 0xfffffffc or address & 3:
            raise ValueError('Texture pointer outside source image')
        return struct.unpack_from('<I', image, offset)[0]

    if mode == 2:
        array, count, rotation = packed + 8, word(packed + 4), 0
    elif mode == 5:
        count, rotation = packed, 0
    else:
        count, rotation = packed & 0xffff, packed >> 16
    if not 1 <= count <= 256 or rotation >= count or array & 3:
        raise ValueError('Invalid source texture binding extent')

    # Preserve the legacy converter/native recipe's bank numbering. Validate
    # every referenced chunk; an unknown pointer must not become texture zero.
    offsets = {}
    at = 0
    while True:
        at = texture.find(b'GBIX', at)
        if at < 0:
            break
        offsets[at] = len(offsets)
        at += 8
    result = []
    for index in range(count):
        address = word(array + ((index + rotation) % count) * 4)
        if mode == 5:
            length = word(address+4)
            if not 1 <= length <= 256:
                raise ValueError('Invalid PLAY skin texture count')
            pages = [word(address+8+k*4) for k in range(length)]
            if index == 0:
                primary = pages
            elif len(pages) != len(primary) or pages[1:] != primary[1:]:
                raise ValueError('Inconsistent secondary PLAY skin textures')
            if index:
                pages = pages[:1]
        else:
            pages = [address]
        for page in pages:
            at = page - texture_base
            if at not in offsets or at + 8 > len(texture):
                raise ValueError('Texture pointer does not identify a source GBIX chunk')
            pvr = at + 8 + struct.unpack_from('<I', texture, at + 4)[0]
            if pvr + 16 > len(texture) or texture[pvr:pvr + 4] != b'PVRT':
                raise ValueError('Invalid source PVRT header')
            size = struct.unpack_from('<I', texture, pvr + 4)[0]
            if size < 8 or pvr + 8 + size > len(texture):
                raise ValueError('Source PVR chunk exceeds texture bank')
            result.append(offsets[at])
    return result
