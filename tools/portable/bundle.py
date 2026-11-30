#!/usr/bin/env python3
"""Package project-built modules and notices for EBOOT's DATA.PSAR section.

Retail includes the Media Engine, JPEG and converter modules, the runtime notice
and the installer recipe. Development bundles may also include a crash reporter.
The recipe must be payload-free metadata produced by its reviewed
generator; this container does not establish authorship or audit recipe content.
No disc bytes, artwork, converted game assets, or replay captures belong here.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

MAGIC = b'JGRBND2\0'
HEADER = struct.Struct('<8s4I')
ENTRY = struct.Struct('<4I')
LIMITS = (256 * 1024, 256 * 1024, 128 * 1024, 4 * 1024 * 1024, 8 * 1024 * 1024, 1024 * 1024)
NAMES = ('jgr_me.prx', 'jgr_crash.prx', 'crash_handler_license.txt', 'install.recipe', 'setup.prx', 'jgr_jpeg.prx')


def module(data):
    if (len(data) < 52 or data[:7] != b'\x7fELF\x01\x01\x01' or
            struct.unpack_from('<HH', data, 16) != (0xffa0, 8) or
            struct.unpack_from('<H', data, 40)[0] != 52):
        raise ValueError('Expected a built little-endian MIPS PSP PRX')


def validate(data):
    if len(data) < HEADER.size:
        raise ValueError('Truncated runtime bundle')
    magic, version, count, total, crc = HEADER.unpack_from(data)
    roles = (1, 3, 4, 5, 6) if version == 3 else tuple(range(1, count + 1)) if count in (5, 6) else ()
    if magic != MAGIC or version not in (2, 3) or count != len(roles) or not roles or total != len(data):
        raise ValueError('Invalid runtime bundle header')
    cursor = HEADER.size + count * ENTRY.size
    table = data[HEADER.size:cursor]
    if len(table) != count * ENTRY.size or zlib.crc32(table) & 0xffffffff != crc:
        raise ValueError('Runtime bundle index checksum mismatch')
    rows = []
    for index in range(count):
        role, offset, size, checksum = ENTRY.unpack_from(table, index * ENTRY.size)
        if role != roles[index] or offset != cursor or not 0 < size <= LIMITS[role - 1] or size > len(data) - cursor:
            raise ValueError('Invalid runtime bundle entry')
        payload = data[cursor:cursor + size]
        if zlib.crc32(payload) & 0xffffffff != checksum:
            raise ValueError('Runtime bundle payload checksum mismatch')
        if NAMES[role - 1].endswith('.prx'):
            module(payload)
        rows.append({'role': role, 'name': NAMES[role - 1], 'bytes': size,
                     'sha256': hashlib.sha256(payload).hexdigest(), 'crc32': '%08x' % checksum})
        cursor += size
    if cursor != len(data):
        raise ValueError('Runtime bundle trailing content')
    return {'schema': 1, 'index_crc32': '%08x' % crc, 'bytes': len(data),
            'sha256': hashlib.sha256(data).hexdigest(), 'entries': rows,
            'scope': 'Container integrity and module format; recipe content/provenance audited separately'}


def build(me, crash, notice, recipe=None, converter=None, jpeg=None):
    if recipe is None or converter is None:
        raise ValueError('Runtime bundle requires installer instructions and converter PRX')
    if crash is None and jpeg is None:
        raise ValueError('Retail runtime bundle requires the JPEG decoder')
    paths = [(role, Path(path)) for role, path in enumerate(
        (me, crash, notice, recipe, converter, jpeg), 1) if path is not None]
    payloads = []
    for role, path in paths:
        if not 0 < path.stat().st_size <= LIMITS[role - 1]:
            raise ValueError('Runtime bundle input exceeds its limit: ' + path.name)
        data = path.read_bytes()
        if NAMES[role - 1].endswith('.prx'):
            module(data)
        elif role == 3:
            text = data.decode('utf-8')
            if not text.strip() or '\0' in text:
                raise ValueError('Required runtime notice must be nonempty UTF-8 text')
        payloads.append(data)
    offset = HEADER.size + len(paths) * ENTRY.size
    entries = []
    for (role, _), payload in zip(paths, payloads):
        entries.append(ENTRY.pack(role, offset, len(payload), zlib.crc32(payload) & 0xffffffff))
        offset += len(payload)
    table = b''.join(entries)
    data = HEADER.pack(MAGIC, 2 if crash is not None else 3, len(paths), offset, zlib.crc32(table) & 0xffffffff) + table + b''.join(payloads)
    return data, validate(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--me', type=Path, required=True)
    parser.add_argument('--crash', type=Path)
    parser.add_argument('--notice', type=Path, required=True)
    parser.add_argument('--recipe', type=Path, required=True)
    parser.add_argument('--converter', type=Path, required=True, help='Project-built converter PRX, never original game code')
    parser.add_argument('--jpeg', type=Path, help='On-demand JPEG decoder PRX')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--receipt', type=Path)
    args = parser.parse_args()
    try:
        data, receipt = build(args.me, args.crash, args.notice, args.recipe, args.converter, args.jpeg)
        args.out.parent.mkdir(parents=True, exist_ok=True)
        temporary = args.out.with_name(args.out.name + '.tmp')
        temporary.write_bytes(data)
        temporary.replace(args.out)
        if args.receipt:
            args.receipt.write_text(json.dumps(receipt, indent=2) + '\n')
        print(json.dumps(receipt, indent=2))
    except (ValueError, OSError) as error:
        parser.exit(1, str(error) + '\n')


if __name__ == '__main__':
    main()
