#!/usr/bin/env python3
"""Audit prepared non-city model topology against a user's original disc.

Read-only: outputs counts, provenance and hashes, never game payloads. City
runtime restoration has a separate host inventory because its stored JGS
counts intentionally differ from the loaded meshes. A matching count rules
out subdivision inflation; it is not a proof of identical vertex attributes.
"""
import argparse
from collections import Counter
import ctypes
from functools import lru_cache
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/portable'))
from disc import Disc
import ninjalib as nl


def word(data, offset):
    return struct.unpack_from('<I', data, offset)[0]


class Sources:
    def __init__(self, disc):
        self.disc = disc
        self.manifest = {}

    @lru_cache(maxsize=256)
    def read(self, name):
        name = name.removeprefix('decompile/')
        if name.startswith('extracted/'):
            entry = self.disc.entry(name.removeprefix('extracted/'))
            data = self.disc.extent(entry.lba, entry.size)
        else:
            prefix, archive, member = name.split('/')
            assert prefix == 'afs', name
            index = int(member.split('_')[0])
            entry = self.disc.entry('JETRADIO/' + archive + '.AFS')
            header = self.disc.extent(entry.lba, 8)
            assert header[:4] in (b'AFS\0', b'AFS ') and index < word(header, 4)
            table_at = 8 + index * 8
            table = self.disc.extent(entry.lba + table_at // 2048,
                                     table_at % 2048 + 8)
            offset, size = struct.unpack_from('<II', table, table_at % 2048)
            assert offset + size <= entry.size
            raw = self.disc.extent(entry.lba + offset // 2048, offset % 2048 + size)
            data = raw[offset % 2048:]
        self.manifest[name] = dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
        return data

    @lru_cache(maxsize=8192)
    def model(self, source, base, root, collision=False):
        data = self.read(source)
        stack, seen, rows = [root], set(), []
        while stack:
            address = stack.pop()
            assert address not in seen and len(seen) < 4096
            seen.add(address)
            at = address - base
            assert 0 <= at <= len(data) - (68 if collision else 52), (source, hex(address))
            if collision:
                rows.append(dict(address=address, triangles=0, hidden=False))
                child, sibling = struct.unpack_from('<II', data, at + 60)
            else:
                node = nl.read_object(data, address, base)
                triangles = []
                if node['model']:
                    polygon = word(data, node['model'] - base + 4)
                    if polygon:
                        triangles = nl.parse_plist(data, polygon - base)
                rows.append(dict(address=address, triangles=len(triangles), hidden=bool(node['ev'] & 8)))
                child, sibling = node['child'], node['sib']
            if sibling:
                stack.append(sibling)
            if child:
                stack.append(child)
        return rows

    def spec(self, text, options):
        fields = text.split(':')
        source = fields[1]
        if fields[4] == 'rawat':
            base, root = int(fields[5], 16), int(fields[6], 16)
        else:
            data = self.read(source)
            assert data[:4] == b'PLAY'
            at, roots = word(data, 4), []
            while word(data, at):
                if word(data, at) == 1:
                    roots.append(word(data, at + 4))
                at += 8
            base, root = 0, roots[int(options.get('lod', 0))]
        return source, base, root, self.model(source, base, root, 'collision-tree=1' in fields)


def corner_key(vertex):
    # Preserve every vertex attribute, including bone ownership and normals.
    return vertex


def canonical(triangle):
    return min(triangle, triangle[1:] + triangle[:1], triangle[2:] + triangle[:2])


def jgc_inventory(data):
    assert data[:4] in (b'JGC1', b'JGC2', b'JGC3')
    h = struct.unpack_from('<16I', data, 4)
    nc, nb, nbat, nv, ni, nt, nm, oc, ob, oba, ov, oi, ot, om, ok, op = h
    stride = {b'JGC1': 24, b'JGC2': 28, b'JGC3': 40}[data[:4]]
    batches = [struct.unpack_from('<II4H', data, oba + 16 * i) for i in range(nbat)]
    indices = struct.unpack_from('<%dH' % ni, data, oi)
    models = []
    for ci in range(nc):
        first, count = struct.unpack_from('<II', data, oc + ci * 48)
        name = data[oc + ci * 48 + 32:oc + ci * 48 + 48].split(b'\0')[0].decode('ascii')
        row = dict(model=ci, name=name, bones=count, triangles=0, hidden_triangles=0,
                   repeated_corner_triangles=0, rigid_zero_area_triangles=0,
                   identical_oriented_triangles=0, unlit_or_outline_triangles=0, bone_triangles=[])
        for bone in range(first, first + count):
            ev = struct.unpack_from('<H', data, ob + bone * 48 + 2)[0]
            b0, bn = struct.unpack_from('<II', data, ob + bone * 48 + 40)
            bone_count = 0
            seen = set()
            for bi in range(b0, b0 + bn):
                vo, ix, nvert, nidx, tex, flags = batches[bi]
                assert nidx % 3 == 0 and vo + nvert <= nv and ix + nidx <= ni
                bone_count += nidx // 3
                # Flag 8 also marks unlit non-character meshes, not just outlines.
                row['unlit_or_outline_triangles'] += (nidx // 3) if flags & 8 else 0
                vertices = [data[ov + (vo + i) * stride:ov + (vo + i + 1) * stride] for i in range(nvert)]
                positions = [struct.unpack_from('<3f', v, 12) for v in vertices]
                owners = [struct.unpack_from('<H', v, 24)[0] if stride >= 28 else bone for v in vertices]
                for k in range(ix, ix + nidx, 3):
                    tri = indices[k:k + 3]
                    assert all(i < nvert for i in tri)
                    corners = tuple(corner_key(vertices[i]) for i in tri)
                    same = len(set((owners[i], positions[i]) for i in tri)) < 3
                    row['repeated_corner_triangles'] += same
                    if len({owners[i] for i in tri}) == 1:
                        a, b, c = [positions[i] for i in tri]
                        ab, ac = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
                        cross = tuple(ab[i] * ac[(i + 1) % 3] - ab[(i + 1) % 3] * ac[i] for i in range(3))
                        row['rigid_zero_area_triangles'] += not any(cross)
                    key = tex, flags, canonical(corners)
                    row['identical_oriented_triangles'] += key in seen
                    seen.add(key)
            row['bone_triangles'].append(bone_count)
            row['triangles'] += bone_count
            if ev & 8:
                row['hidden_triangles'] += bone_count
        models.append(row)
    # The backing index array may include alignment gaps. Only batch spans
    # count as triangles; ni/3 would misreport padding as geometry.
    return dict(models=models, stored_index_words=ni, referenced_triangles=sum(r['triangles'] for r in models))


def graffiti_inventory(sources, assets, jobs):
    from object_graffiti import mesh
    player_sources = {}
    for job in jobs.values():
        for spec in job['specs']:
            source = spec.split(':')[1]
            if source.startswith('afs/PLAYER/') and source not in player_sources.values():
                data = sources.read(source)
                if data[:4] == b'PLAY':
                    player_sources[word(data, word(data, 8))] = source
    rows = []
    names = ['objectgraffiti.bin', 'finalgraffiti.bin',
             *[f'walltags{s}.bin' for s in (1, 2, 3, 5, 6)],
             *[f'skatergraffiti{i:02d}.bin' for i in range(16)]]
    for name in names:
        data = (assets / name).read_bytes()
        magic, count = struct.unpack_from('<4sI', data)
        assert magic in (b'GFO2', b'CWT1', b'FGT1')
        at = 8
        for index in range(count):
            start = at
            length = word(data, at) if magic != b'GFO2' else 0
            at += 4 if magic == b'CWT1' else 16 if magic == b'FGT1' else 0
            bank, chain, ordinal, address, kind, nv, flags, nb = struct.unpack_from('<8I', data, at)
            if magic == b'CWT1':
                source, base = f'afs/STAGE{bank}/000_st{bank}dat.bin', 0x8cb00000
            elif magic == b'FGT1':
                source, base = 'afs/STAGELAST/001_lastdat.bin', 0x8cb00000
            elif bank == 63 and chain == 7:
                source, base = player_sources[ordinal], 0
            else:
                source, base = f'afs/MISSIONSET/{bank:03d}_mission_set_{bank:02d}.bin', 0x8cde6000
            materials = [] if magic != b'GFO2' else None
            _, bones, vertices = mesh(sources.read(source), address, base, materials)
            assert nv % 3 == 0
            packed = b''.join(struct.pack('<2fI3fI', *v) for v in vertices)
            vertex_at = at + 260 + nb * 48
            equal = len(bones) == nb and len(vertices) == nv and packed == data[vertex_at:vertex_at + nv * 28]
            rows.append(dict(file=name, template=index, source=source, address=address,
                             triangles=nv // 3, source_triangles=len(vertices) // 3,
                             source_vertices_equal=equal))
            assert equal, (name, index)
            at = start + length if length else vertex_at + nv * 28
        assert at == len(data), name
    return rows


def pedestrian_inventory(assets):
    from ped_native_assets import Jgc, decode_sidecar, decode_model
    rows = []
    for stage in (1, 2, 3, 5):
        name = f'people{stage}_native.jpn'
        bank = Jgc((assets / f'people{stage}_compact.jgc').read_bytes())
        models = decode_sidecar(bank, (assets / name).read_bytes())
        for ci, model in enumerate(models):
            expected = []
            b0, bn = bank.char(ci)[:2]
            for bi in range(b0, b0 + bn):
                first, count = bank.bone(bi)[-2:]
                for at in range(first, first + count):
                    vo, _, _, ni, tex, flags = bank.batch(at)
                    ix = bank.batch_indices(at)
                    expected.extend(((tex, flags), canonical(tuple(bank.vertex(vo + j)[:28] for j in ix[k:k + 3])))
                                    for k in range(0, ni, 3))
            actual = [(material, canonical(vertices)) for material, vertices in decode_model(bank, model)]
            assert Counter(actual) == Counter(expected), (name, ci)
            triangles = sum(g[6] for g in model['groups'])
            slots = sum(g[3] - 2 if g[7] else g[3] // 3 for g in model['groups'])
            rows.append(dict(file=name, model=ci, triangles=triangles,
                             strip_connector_slots=slots - triangles, exact_triangles=True))
    return rows


def roster_inventory(assets):
    from character_roster import model_bank
    data = (assets / 'chars_roster.bin').read_bytes()
    bank = (assets / 'chars_compact.jgc').read_bytes()
    assert data[:4] == b'JCR1'
    rows = []
    for ci in range(word(data, 4)):
        at, size, _, _ = struct.unpack_from('<4I', data, 32 + ci * 16)
        expected, _ = model_bank(bank, ci)
        actual = data[at:at + size]
        assert actual == expected, ci
        info = jgc_inventory(actual)
        rows.append(dict(model=ci, embedded_models=len(info['models']),
                         triangles=info['referenced_triangles'], exact_bank=True))
    return rows


def pedestrian_packing_probe(assets):
    """Try the existing C strip helper in host memory, without changing assets.

    Retain each original group unless its ordered triangle list or rebuilt
    strip has fewer indices (or equal indices with fewer connector slots).
    Keep triangle order, winding, provoking vertices and draw boundaries.
    Counts are totals over the banks, not measurements of any frame.
    """
    from ped_native_assets import Jgc, decode_sidecar, expand_strip
    rows = []
    with tempfile.TemporaryDirectory(prefix='jgr-strip-audit-') as directory:
        directory = Path(directory)
        source, library = directory / 'probe.c', directory / 'probe.so'
        source.write_text('#include "char_strip.h"\n'
                          'unsigned audit_strip(unsigned short *out, unsigned capacity, '
                          'const unsigned short *in, unsigned count)\n'
                          '{return char_strip_indices(out,capacity,in,count);}\n')
        subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-I', str(ROOT / 'psp/src'),
                        str(source), '-o', str(library)], check=True, capture_output=True)
        loaded = ctypes.CDLL(str(library))
        repack = loaded.audit_strip
        repack.argtypes = [ctypes.POINTER(ctypes.c_ushort), ctypes.c_uint,
                          ctypes.POINTER(ctypes.c_ushort), ctypes.c_uint]
        repack.restype = ctypes.c_uint
        for stage in (1, 2, 3, 5):
            bank = Jgc((assets / f'people{stage}_compact.jgc').read_bytes())
            models = decode_sidecar(bank, (assets / f'people{stage}_native.jpn').read_bytes())
            for ci, model in enumerate(models):
                for gi, group in enumerate(model['groups']):
                    _, _, first, count, _, _, ntri, strip = group
                    original = list(model['indices'][first:first + count])
                    triangles = (list(expand_strip(original)) if strip else
                                 [tuple(original[k:k + 3]) for k in range(0, count, 3)])
                    assert len(triangles) == ntri
                    flat = [i for triangle in triangles for i in triangle]
                    encoded = (ctypes.c_ushort * 1024)()
                    size = repack(encoded, len(encoded),
                                  (ctypes.c_ushort * len(flat))(*flat), len(flat))
                    before = len(original) - 2 - ntri if strip else 0
                    candidates = [(original, bool(strip), before), (flat, False, 0)]
                    if size:
                        candidates.append((list(encoded[:size]), True, size - 2 - ntri))
                    selected, output_strip, after = min(candidates, key=lambda c: (len(c[0]), c[2]))
                    decoded = (list(expand_strip(selected)) if output_strip else
                               [tuple(selected[k:k + 3]) for k in range(0, len(selected), 3)])
                    assert decoded == triangles, (stage, ci, gi)
                    rows.append(dict(stage=stage, model=ci, group=gi, triangles=ntri,
                                     indices_before=count, indices_after=len(selected),
                                     connectors_before=before, connectors_after=after,
                                     output_strip=output_strip, same_ordered_triangles=True))
    def totals(items):
        return dict(groups=len(items),
                    **{k: sum(r[k] for r in items) for k in
                       ('triangles', 'indices_before', 'indices_after', 'connectors_before', 'connectors_after')},
                    changed_groups=sum(r['indices_after'] != r['indices_before'] or
                                       r['connectors_after'] != r['connectors_before'] for r in items))
    return dict(summary=totals(rows),
                by_stage={str(stage): totals([r for r in rows if r['stage'] == stage]) for stage in (1, 2, 3, 5)},
                rows=rows)


def auxiliary_inventory(sources, assets):
    import garage_shadow_assets
    data = (assets / 'spray_bubble.jsd').read_bytes()
    assert data[:4] == b'JGBL' and word(data, 8) == 9
    bubbles = []
    for i, root in enumerate((0x8c8e66c4, 0x8c8e649c, 0x8c8e6274)):
        _, count, at, _ = struct.unpack_from('<4I', data, 32 + (i * 3 + 2) * 16)
        triangles = sum(word(data, at + bi * 20 + 8) // 3 for bi in range(count))
        source = sum(n['triangles'] for n in sources.model('afs/PLAYER/016_player_effect_dat.bin', 0x8c8e1000, root))
        assert triangles == source
        bubbles.append(dict(model=i, triangles=triangles, source_triangles=source))
    original_read = Path.read_bytes

    def disc_read(path):
        if path.is_relative_to(ROOT / 'decompile'):
            return sources.read(path.relative_to(ROOT / 'decompile').as_posix())
        return original_read(path)

    with patch.object(Path, 'read_bytes', disc_read):
        expected = garage_shadow_assets.export()
    actual = (assets / 'garageshadow.bin').read_bytes()
    assert actual == expected
    return dict(spray_bubbles=bubbles,
                garage_shadow=dict(exact_source_bank=True, nodes=word(actual, 4),
                                   vertices=word(actual, 8), index_words=word(actual, 12)))


def audit(gdi, assets, output, probe_strip_packing=False):
    output.mkdir(parents=True, exist_ok=True)
    jobs = json.loads((ROOT / 'tools/portable/model_jobs.json').read_text())['jobs']
    results, differences, errors, uncovered = [], [], [], []
    with Disc(gdi) as disc:
        release = disc.identify()
        sources = Sources(disc)
        for path in sorted(assets.iterdir()):
            with path.open('rb') as stream:
                magic = stream.read(4)
            if magic not in (b'JGC1', b'JGC2', b'JGC3'):
                continue
            data = path.read_bytes()
            result = jgc_inventory(data)
            result.update(file=path.name, bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
            job = jobs.get(path.name)
            if not job or len(job['specs']) != len(result['models']):
                uncovered.append(path.name)
                results.append(result)
                continue
            for model, spec in zip(result['models'], job['specs']):
                try:
                    assert model['name'] == spec.split(':')[0][:15], (model['name'], spec.split(':')[0])
                    source, base, root, nodes = sources.spec(spec, job['options'])
                    model.update(source=source, base=base, root=root, source_bones=len(nodes),
                                 source_triangles=sum(n['triangles'] for n in nodes))
                    expected = [n['triangles'] for n in nodes]
                    model['bone_counts_equal'] = model['bone_triangles'] == expected
                    model['excess_triangles'] = model['triangles'] - model['source_triangles']
                    if model['excess_triangles'] or not model['bone_counts_equal']:
                        differences.append(dict(file=path.name, **model))
                except (AssertionError, ValueError, KeyError, IndexError, struct.error) as exc:
                    model['source_error'] = str(exc)
                    errors.append(dict(file=path.name, model=model['model'], error=str(exc)))
            results.append(result)
        graffiti = graffiti_inventory(sources, assets, jobs)
        pedestrians = pedestrian_inventory(assets)
        roster = roster_inventory(assets)
        auxiliary = auxiliary_inventory(sources, assets)
        manifest = sources.manifest
    all_models = [m for bank in results for m in bank['models']]
    summary = dict(release=release, banks=len(results), models=len(all_models),
                   stored_index_words=sum(b['stored_index_words'] for b in results),
                   referenced_triangles=sum(m['triangles'] for m in all_models),
                   source_compared_models=sum('source_triangles' in m for m in all_models),
                   exact_per_bone_counts=sum(m.get('bone_counts_equal', False) for m in all_models),
                   positive_count_differences=sum(m.get('excess_triangles', 0) > 0 for m in all_models),
                   source_errors=errors, uncovered_banks=uncovered,
                   graffiti=dict(banks=len({r['file'] for r in graffiti}), templates=len(graffiti),
                                 triangles=sum(r['triangles'] for r in graffiti), source_vertices_equal=True),
                   pedestrians=dict(banks=4, models=len(pedestrians),
                                    triangles=sum(r['triangles'] for r in pedestrians),
                                    connector_slots=sum(r['strip_connector_slots'] for r in pedestrians),
                                    exact_triangles=True),
                   roster=dict(entries=len(roster), exact_embedded_banks=True),
                   auxiliary=auxiliary,
                   totals={k: sum(m[k] for m in all_models) for k in
                           ('repeated_corner_triangles', 'rigid_zero_area_triangles',
                            'identical_oriented_triangles', 'unlit_or_outline_triangles', 'hidden_triangles')})
    if probe_strip_packing:
        probe = pedestrian_packing_probe(assets)
        (output / 'pedestrian-repack-probe.json').write_text(json.dumps(probe, indent=2) + '\n')
        summary['pedestrian_packing_probe'] = probe['summary']
    candidates = [dict(file=b['file'], **m) for b in results for m in b['models']
                  if m['repeated_corner_triangles'] or m['identical_oriented_triangles']]
    candidates.sort(key=lambda m: m['repeated_corner_triangles'] + m['identical_oriented_triangles'], reverse=True)
    for name, content in (('models.json', results), ('differences.json', differences),
                          ('candidates.json', candidates), ('sources.json', manifest), ('summary.json', summary),
                          ('graffiti.json', graffiti), ('pedestrians.json', pedestrians), ('roster.json', roster)):
        (output / name).write_text(json.dumps(content, indent=2) + '\n')
    print(json.dumps(summary, indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--gdi', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--probe-strip-packing', action='store_true',
                        help='compile the existing strip helper with cc and test repacking in host memory')
    args = parser.parse_args()
    audit(args.gdi, args.assets, args.out, args.probe_strip_packing)
