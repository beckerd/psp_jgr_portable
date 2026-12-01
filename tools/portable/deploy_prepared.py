#!/usr/bin/env python3
"""Install already prepared assets and finish verification on the computer.

An unchanged completed asset pack is reused without reopening its files.
Otherwise destination assets are hashed once and only missing/different files
are copied. Completion is published LAST. No disc conversion runs on PSP.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import time
import zlib

import bundle
from install_plan import HEADER, RECORD, MAGIC
from package import asset_location, asset_manifest, grind_city_input_crc32, GRIND_CITY_FILES, LAYOUT_VERSION, MANIFEST_NAME

ROOT = Path(__file__).resolve().parents[2]

# These four released files can also be installed directly from a Memory
# Stick copy, where the preparer's SHA-256 report was never written.
LEGACY_CITY_SHA256 = (
    'c1a101141315aaf0f7bce7dd646de5ac24daecfae04b57b3022e26f02d41512d',
    'b50785525bb2bc1690bde94dde2c99dd58977383b9b80bd7c8284f40ed42e4d7',
    'bfbf8320ec9f7b91a144689b7107236724271d9974abf1834aa81e12ae0a8a63',
    '0ed16f939010f8a602e1817e4a6b4fc11c38893b4275b345cb2d2c5eef191686',
)


def release_data(eboot, rows):
    data = eboot.read_bytes()
    if len(data) < 40 or data[:4] != b'\0PBP':
        raise ValueError('Invalid EBOOT')
    offsets = struct.unpack_from('<8I', data, 8)
    if offsets[0] != 40 or list(offsets) != sorted(offsets) or offsets[-1] >= len(data):
        raise ValueError('Invalid EBOOT offsets')
    packed = data[offsets[-1]:]
    report = bundle.validate(packed)
    payloads = {}
    for i, entry in enumerate(report['entries']):
        _, offset, size, _ = bundle.ENTRY.unpack_from(packed, bundle.HEADER.size + i * bundle.ENTRY.size)
        payloads[entry['name']] = packed[offset:offset + size]
    plan = payloads['install.recipe']
    if len(plan) < HEADER.size:
        raise ValueError('Truncated conversion instructions')
    magic, version, stride, count, available, crc, manifest_crc, layout, appendix = HEADER.unpack_from(plan)
    manifest = asset_manifest(rows)
    if (magic != MAGIC or version not in (3, 4) or stride != RECORD.size or
            count != len(rows) or available != count or layout != LAYOUT_VERSION or
            len(plan) != HEADER.size + count * stride + appendix or
            zlib.crc32(plan[HEADER.size:]) != crc or zlib.crc32(manifest) != manifest_crc):
        raise ValueError('EBOOT does not match the prepared asset catalog')
    for i, row in enumerate(sorted(rows, key=lambda r: r['path'])):
        record = RECORD.unpack_from(plan, HEADER.size + i * stride)
        if (record[1] != row['bytes'] or record[6] != struct.pack('<I', row['crc32']) + bytes(28) or
                record[7].split(b'\0')[0].decode('ascii') != row['path']):
            raise ValueError('EBOOT asset record mismatch: ' + row['path'])
    index = data[:40] + packed[:bundle.HEADER.size + len(payloads) * bundle.ENTRY.size]
    return data, manifest, payloads, report['index_crc32'], b'JGRCCH1\0' + index


def startup_image(assets, rows, manifest, registry):
    entries = re.findall(r'\{"([a-zA-Z0-9_.-]+)",(\d+)u\}', registry.read_text())
    if not entries or len({name for name, _ in entries}) != len(entries):
        raise ValueError('Invalid startup table registry')
    expected = {r['path']: r for r in rows}
    body = bytearray()
    registry_bytes = bytearray()
    for name, size in entries:
        size = int(size)
        data = (assets / name).read_bytes()
        row = expected.get(name)
        if (not row or row['bytes'] != size or len(data) != size or
                hashlib.sha256(data).hexdigest() != row['sha256']):
            raise ValueError('Startup table differs from catalog: ' + name)
        registry_bytes += name.encode('ascii') + b'\0' + struct.pack('<I', size)
        body += data
    if len(body) + 48 > 1024 * 1024:
        raise ValueError('Startup tables exceed runtime limit')
    header = struct.pack('<8s8I', b'JGRBOOT1', 1, 48 + len(body), len(entries),
                         zlib.crc32(manifest), LAYOUT_VERSION, len(rows),
                         zlib.crc32(registry_bytes), zlib.crc32(body))
    return header + struct.pack('<2I', zlib.crc32(header), 0) + body


def file_identity(path):
    """One content pass; fstat the open descriptor, not another path lookup."""
    try:
        with path.open('rb') as stream:
            info = os.fstat(stream.fileno())
            if not stat.S_ISREG(info.st_mode):
                raise ValueError('Not a regular file: ' + str(path))
            sha = hashlib.sha256()
            total = 0
            for block in iter(lambda: stream.read(1024 * 1024), b''):
                sha.update(block)
                total += len(block)
            if total != info.st_size:
                raise ValueError('File changed while reading: ' + str(path))
            return total, sha.hexdigest()
    except FileNotFoundError:
        return None


def destination(root, relative):
    path = root / relative
    if not path.resolve().is_relative_to(root) or path.is_symlink():
        raise ValueError('Destination escapes installation: ' + str(path))
    return path


def completed_assets(target, manifest, count):
    try:
        receipt = destination(target, 'data/cache/assets.checked').read_bytes()
        expected = f'JGR_CHECKED 1\n{zlib.crc32(manifest):08x} {LAYOUT_VERSION} {count} '.encode('ascii')
        return (receipt.startswith(expected) and
                re.fullmatch(b'[0-9a-f]{8}\n', receipt[len(expected):]) is not None and
                destination(target, 'data/assets/' + MANIFEST_NAME).read_bytes() == manifest)
    except FileNotFoundError:
        return False


def prepared_city_files(directory, manifest):
    directory=Path(directory)
    seal=(directory/'ready.bin').read_bytes()
    if len(seal) not in (32,48):raise ValueError('Invalid prepared city receipt')
    h=struct.unpack_from('<8I',seal)
    if h[0]!=0x31434647 or (h[1],len(seal)) not in ((1,32),(2,48)):
        raise ValueError('Invalid prepared city receipt')
    source_key=grind_city_input_crc32(manifest)
    known_legacy=(h[1]==1 and source_key==0x5779222c and h[7]==0xa761fbbb and
                  h[2] in (0x1c5625d0,0xe27da7d5,0x8c38f0aa,0x0e554c68))
    if not (h[1:3]==(1,zlib.crc32(manifest)) or known_legacy or
            (source_key and h[1:3]==(2,source_key))):
        raise ValueError('Prepared city belongs to another asset pack')
    report_path=directory/'report.json'
    report=json.loads(report_path.read_text())['files'] if report_path.exists() else None
    if h[1]==1 and not known_legacy and report is None:
        raise ValueError('Legacy prepared city requires its SHA-256 report')
    expected_crcs=struct.unpack_from('<4I',seal,32) if h[1]==2 else None
    files={};heads=[];crcs=[]
    for i,name in enumerate(GRIND_CITY_FILES):
        data=(directory/name).read_bytes()
        crc=zlib.crc32(data);crcs.append(crc)
        if len(data)<32 or len(data)!=h[3+i] or (expected_crcs and crc!=expected_crcs[i]):
            raise ValueError('Prepared city checksum mismatch: '+name)
        if report is not None or known_legacy:
            sha=hashlib.sha256(data).hexdigest()
            if ((known_legacy and sha!=LEGACY_CITY_SHA256[i]) or
                (report is not None and (len(data)!=report[name]['bytes'] or sha!=report[name]['sha256']))):
                raise ValueError('Prepared city checksum mismatch: '+name)
        files[name]=data;heads.append(struct.unpack_from('<8I',data))
    if (tuple(v[0] for v in heads)!=(0x3153474a,0x3153524a,0x354f564a,0x334d474a) or
            heads[1][1]!=6 or heads[1][7]!=heads[3][1] or heads[2][3]!=h[7] or
            heads[0][1]!=heads[3][2] or heads[0][2]!=heads[1][5] or
            heads[0][3]!=heads[1][6] or heads[2][1]!=heads[0][2]):
        raise ValueError('Prepared city sidecar mismatch')
    if h[1]==1 and source_key:
        seal=struct.pack('<12I',h[0],2,source_key,*h[3:],*crcs)
    files['ready.bin']=seal
    return files


def deploy(assets, eboot, target, rows, backup, registry, progress=print, verify_all=False, previous_rows=None, grind_signs_cache=None, grind_city_cache=None):
    started = time.monotonic()
    assets, target, backup = assets.resolve(), target.resolve(), backup.resolve()
    if assets == target / 'data/assets' or backup.is_relative_to(target):
        raise ValueError('Use separate prepared assets and backup directories')
    signs = None
    if grind_signs_cache is not None:
        signs = grind_signs_cache.read_bytes()
        if (len(signs) < 76 or len(signs) > 2 * 1024 * 1024 or
                struct.unpack_from('<I', signs)[0] != 0x31505347 or
                struct.unpack_from('<I', signs, 4)[0] not in (2, 3) or
                struct.unpack_from('<I', signs, 8)[0] != len(signs)):
            raise ValueError('Invalid prepared Grind sign cache')
        check = bytearray(signs)
        expected = struct.unpack_from('<I', check, 16)[0]
        struct.pack_into('<I', check, 16, 0)
        checksum = 2166136261
        for value in check:
            checksum = ((checksum ^ value) * 16777619) & 0xffffffff
        if checksum != expected:
            raise ValueError('Prepared Grind sign cache checksum mismatch')
    data, manifest, payloads, index_crc, bundle_receipt = release_data(eboot, rows)
    city=prepared_city_files(grind_city_cache,manifest) if grind_city_cache else None
    startup = startup_image(assets, rows, manifest, registry)
    backup.mkdir(parents=True, exist_ok=False)
    target.mkdir(parents=True, exist_ok=True)
    trusted = not verify_all and completed_assets(target, manifest, len(rows))
    previous = {}
    if not trusted and not verify_all and previous_rows is not None:
        old_manifest = asset_manifest(previous_rows)
        if completed_assets(target, old_manifest, len(previous_rows)):
            previous = {r['path']: (r['bytes'], r['sha256'], r['crc32']) for r in previous_rows}
    pending = [] if trusted else [r for r in rows if previous.get(r['path']) != (r['bytes'], r['sha256'], r['crc32'])]
    report = dict(target=str(target), backup=str(backup), assets_verified=0, assets_reused=0,
                  assets_copied=0, asset_bytes_read=0, files_written=[], saves_modified=False)
    backed = set()

    def preserve(relative):
        path = destination(target, relative)
        if relative not in backed and path.exists():
            old = backup / relative
            old.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, old)
            backed.add(relative)

    def publish(relative, content=None, source=None, expected=None):
        path = destination(target, relative)
        path.parent.mkdir(parents=True, exist_ok=True)
        temporary = path.with_name(path.name + '.desktop-tmp')
        preserve(relative)
        # Never truncate a foreign or interrupted temporary.
        try:
            with temporary.open('xb') as out:
                if content is not None:
                    out.write(content)
                    expected = len(content), hashlib.sha256(content).hexdigest()
                else:
                    with source.open('rb') as src:
                        shutil.copyfileobj(src, out, 1024 * 1024)
                out.flush()
                os.fsync(out.fileno())
            if file_identity(temporary) != expected:
                raise ValueError('Destination verification failed: ' + relative)
            os.replace(temporary, path)
        except BaseException:
            # Leave the receipt absent on any failure; preserve old data.
            raise
        report['files_written'].append(dict(path=relative, bytes=expected[0], sha256=expected[1]))

    # Remove completion before any mutation. Failure/cancellation must never
    # leave a previous receipt blessing a partially updated installation.
    seal = destination(target, 'data/cache/assets.checked')
    preserve('data/cache/assets.checked')
    seal.unlink(missing_ok=True)
    report['assets_reused'] = len(rows) - len(pending)
    if report['assets_reused']:
        progress(f'Reusing {report["assets_reused"]} assets from completed pack; {len(pending)} to verify/update')
    for i, row in enumerate(sorted(pending, key=lambda r: r['path'])):
        relative = 'data/assets/' + asset_location(row['path'])
        expected = row['bytes'], row['sha256']
        found = file_identity(destination(target, relative))
        if found:
            report['asset_bytes_read'] += found[0]
        if found != expected:
            publish(relative, source=assets / row['path'], expected=expected)
            report['assets_copied'] += 1
        report['assets_verified'] += 1
        if i % 128 == 0 or i + 1 == len(pending):
            progress(f'Computer verification: {i + 1}/{len(pending)} assets; {report["assets_copied"]} updated')
    publish('data/assets/' + MANIFEST_NAME, content=manifest)
    cache = 'data/cache/modules/' + index_crc + '/'
    for name, content in payloads.items():
        publish(cache + name, content=content)
    publish(cache + 'bundle.checked', content=bundle_receipt)
    publish('data/cache/startup-tables.bin', content=startup)
    if signs is not None:
        publish('data/cache/grind_signs.gsp', content=signs)
    if city is not None:
        ready='data/cache/grind_city/ready.bin'
        preserve(ready);destination(target,ready).unlink(missing_ok=True)
        for name,content in city.items():publish('data/cache/grind_city/'+name,content=content)
    publish('EBOOT.PBP', content=data)
    (target / 'data/log').mkdir(parents=True, exist_ok=True)
    # Flush the installed data before allowing the PSP fast boot path.
    if hasattr(os, 'sync'):
        os.sync()
    receipt = f'JGR_CHECKED 1\n{zlib.crc32(manifest):08x} {LAYOUT_VERSION} {len(rows)} 00000000\n'
    publish('data/cache/assets.checked', content=receipt.encode('ascii'))
    if hasattr(os, 'sync'):
        os.sync()
    report['seconds'] = round(time.monotonic() - started, 3)
    report['completion_published'] = True
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--assets', type=Path, required=True, help='Matching, already generated data/assets on the computer')
    parser.add_argument('--eboot', type=Path, required=True)
    parser.add_argument('--target', type=Path, required=True, help='PSP/GAME/JGR_PORTABLE on the mounted PSP')
    parser.add_argument('--backup', type=Path, required=True, help='New backup folder on the computer')
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--grind-signs-cache', type=Path, help='Computer-prepared grind_signs.gsp from prepare_grind_signs.py')
    parser.add_argument('--grind-city-cache', type=Path, help='Computer-prepared facade directory from prepare_grind_far_city.py')
    parser.add_argument('--verify-all', action='store_true', help='Repair/check every asset even when the installed pack has a matching completion record')
    parser.add_argument('--previous-catalog', type=Path, help='Previous effective asset catalog, already selected for its native profile; reuse unchanged files only if its manifest and completion record match the PSP')
    args = parser.parse_args()
    from replay_identity import select_catalog
    metadata = Path(__file__).parent
    catalog = select_catalog(json.loads((metadata / 'asset_catalog.json').read_text()), 'native-v1',
                             json.loads((metadata / 'native_replay_identity.json').read_text()))
    result = deploy(args.assets, args.eboot, args.target, catalog['files'], args.backup,
                    ROOT / 'psp/src/source_data_startup_registry.inc', lambda s: print(s, flush=True), args.verify_all,
                    json.loads(args.previous_catalog.read_text())['files'] if args.previous_catalog else None, args.grind_signs_cache, args.grind_city_cache)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps({k: v for k, v in result.items() if k != 'files_written'}, indent=2))


if __name__ == '__main__':
    main()
