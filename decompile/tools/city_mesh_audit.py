#!/usr/bin/env python3
"""Compare the host runtime inventory with original Dreamcast city models.

Run psp/tests/stage_mesh_audit.c first. Every object receives a source-count
comparison; inverse-subdivision success is supplementary evidence only.
Near/far alternatives and inactive city sky copies remain explicitly marked.
"""
import argparse
import collections
import json
from pathlib import Path
import struct

import numpy as np
import ninjalib as nl
import stage_render_assets as sr
from street_prop_types import STAGES as PROP_STAGES


VERTEX = np.dtype([('uv', '<f4', (2,)), ('color', '<u4'), ('xyz', '<f4', (3,))])


def load_source(directory, stage):
    source = object.__new__(sr.Source)
    source.exe = (directory / '1ST_READ.BIN').read_bytes()
    source.data = (directory / f'STAGE{stage}.bin').read_bytes()
    source.image = bytearray(sr.SB - sr.EB + len(source.data))
    source.image[:len(source.exe)] = source.exe
    source.image[sr.SB - sr.EB:] = source.data
    return source


def other_banks(source_directory, assets, output):
    # Original portable_stage.c object-bank tables. These banks merge a
    # model hierarchy into one object, unlike the city node inventory.
    specs = {1: (18, 0x8c107860, 0x8c1078a8), 2: (8, 0x8cc91d70, 0x8cc93010),
             3: (13, 0x8c1bc7e4, 0x8c1bc818), 5: (17, 0x8c2042a8, 0x8c2042ec),
             6: (17, 0x8c20b7f4, 0x8c20b838)}
    results = []
    for stage, (count, near, far) in specs.items():
        source = load_source(source_directory, stage)

        def nodes(root):
            counts = []
            for node, _ in sr.tree(source, root, sr.IDENTITY):
                if not node['model'] or node['ev'] & 8:
                    continue
                _, plist = source.words(node['model'], 2)
                triangles = nl.parse_plist(source.image, plist - sr.EB)
                if triangles:
                    counts.append(len(triangles))
            return counts

        def compare(name, native):
            data = (assets / name).read_bytes()
            header = struct.unpack_from('<4s11I', data)
            assert header[0] == b'JGS1'
            current = []
            for obj in range(header[2]):
                row = struct.unpack_from('<4f4I', data, header[7] + 32 * obj)
                current.append(sum(struct.unpack_from('<II4H', data, header[8] + 16 * b)[3] // 3
                                   for b in range(row[4], row[4] + row[5])))
            assert len(current) == len(native), (name, len(current), len(native))
            results.append(dict(bank=name, objects=len(current), current=sum(current), native=sum(native),
                                differences=[dict(object=i, current=a, native=b)
                                             for i, (a, b) in enumerate(zip(current, native)) if a != b]))

        native = [sum(nodes(table if stage == 2 else source.words(table + 4 * i)[0]))
                  for table in (near, far) for i in range(count)]
        compare(f'stage{stage}_obj.jgs', native)
        if stage == 6:
            native = []
            for record in source.records(0x8c20ae08, 81, 52, 36):
                if record['pid'] in (*range(10), 13, 25, 34):
                    native.extend(nodes(source.words(0x8c20b37c + record['pid'] * 4)[0]))
            compare('grind_lights.jgs', native)
    (output / 'other-jgs.json').write_text(json.dumps(results, indent=2) + '\n')


def triangle_match(restored, reference, tolerance=.002):
    """Match oriented triangles one-to-one, allowing cyclic corner order."""
    if len(restored) != len(reference):
        return False, None
    used = np.zeros(len(reference), dtype=bool)
    maximum = 0.
    for triangle in restored:
        distance = np.full(len(reference), np.inf)
        for turn in range(3):
            distance = np.minimum(distance, np.max(np.abs(np.roll(reference, turn, axis=1) - triangle), axis=(1, 2)))
        distance[used] = np.inf
        index = int(distance.argmin())
        maximum = max(maximum, float(distance[index]))
        if distance[index] > tolerance:
            return False, maximum
        used[index] = True
    return True, maximum


def audit(source_directory, assets, inventory, output):
    rows = [json.loads(line) for line in inventory.read_text().splitlines() if line.startswith('{')]
    for stage in (1, 2, 3, 5, 6):
        source = load_source(source_directory, stage)
        records = {}
        for tag, (table, near, far, stride, count, _) in sr.TABLES[stage].items():
            for record in source.records(table, sr.SECTORS[stage][0], stride, count):
                records[record['address']] = tag, record, near, far
        extras = {1: ((0x8c105e54, 0x8c1063b4, 40, 165), (0x8c105e58, 0x8c106e04, 40, 2)),
                  2: ((0x8c107ce8, 0x8c1086a0, 52, 101),)}
        for table, near, stride, count in extras.get(stage, ()):
            for record in source.records(table, 1, stride, count):
                records[record['address']] = 'extra', record, near, near
        # Runtime street tasks use their dispatch tables, which differ
        # from the legacy DYN model table (and include additional banks).
        if stage in PROP_STAGES:
            for config in (PROP_STAGES[stage], *PROP_STAGES[stage].get('extra_banks', ())):
                for record in source.records(config['tasktable'], config['sectors'], config['stride'], config['typecount']):
                    if record['pid'] in config['types']:
                        records[record['address']] = 'prop', record, config['modeltable'], config.get('far_modeltable', 0)
        metadata = (assets / f'stage{stage}.jrs').read_bytes()
        header = struct.unpack_from('<4s7I', metadata)
        authored = (assets / f'stage{stage}.jgs').read_bytes()[72:76] == b'JGA1'
        raw = (inventory.parent / f'stage{stage}-native.bin').read_bytes()
        model_cache, trees = {}, {}

        def model(address):
            if address not in model_cache:
                vertex_list, polygon_list = source.words(address, 2)
                vertices = nl.parse_vlist(source.image, vertex_list - sr.EB)
                triangles = nl.parse_plist(source.image, polygon_list - sr.EB)
                model_cache[address] = vertices, triangles
            return model_cache[address]

        for row in (r for r in rows if r['stage'] == stage):
            row['inactive_sky_copy'] = bool(row['flags'] & 1)
            row['lod'] = ('background' if row['kind'] == 8 else 'special' if row['kind'] in (6, 7)
                          else 'far' if row['flags'] & 2 else 'near')
            row['mapping'] = 'error'
            if not row['current']:
                row['mapping'] = 'empty'
                continue
            entry = records.get(row['source'])
            special_water = stage == 2 and row['object'] in (261, 262)
            if not entry and not special_water:
                row['mapping'] = 'unmapped'
                continue
            try:
                if special_water:
                    root = 0x8cb7b12c if row['object'] == 261 else 0x8cb7b250
                    transform = sr.IDENTITY
                    first = row['object']
                    row.update(category='water', type=row['object'] - 261, placement=None)
                else:
                    tag, record, near, far = entry
                    row.update(category=tag, type=record['pid'], placement=record)
                    rr = struct.unpack_from('<4H3fHHfI', metadata, 32 + 16 * header[2] + 32 * (row['record'] - 1))
                    assert rr[-1] == row['source']
                    first = rr[2] if row['flags'] & 2 else rr[0]
                    table = far if row['flags'] & 2 else near
                    assert table
                    root = source.words(table + record['pid'] * 4)[0]
                    transform = (nl.mmul(nl.placement_matrix(record['pos'], record['ang']), nl.mscale(*record['scale']))
                                 if tag in ('extra', 'prop') else sr.placement_for(stage, tag, record['pid'], record['pos'], record['ang'], record))
                key = root, tuple(transform)
                if key not in trees:
                    nodes, cache = [], {}
                    for node, matrix in sr.tree(source, root, transform):
                        if not node['model'] or node['ev'] & 8:
                            continue
                        vertices, triangles = model(node['model'])
                        cache.update(vertices)
                        if triangles:
                            nodes.append((node, matrix, dict(cache), triangles))
                    trees[key] = nodes
                ordinal = row['object'] - first
                assert 0 <= ordinal < len(trees[key]), (ordinal, len(trees[key]))
                node, matrix, vertices, triangles = trees[key][ordinal]
                row.update(root=f'0x{root:08x}', model=f'0x{node["model"]:08x}', source_node=f'0x{node["addr"]:08x}',
                           native_triangles=len(triangles), node_ordinal=ordinal, mapping='model')
                row['excess_triangles'] = row['current'] - len(triangles)
                row['ratio'] = row['current'] / len(triangles)
                reference = np.array([[(*nl.xform(matrix, vertices[index][0]), *uv) for index, uv in triangle]
                                      for _, _, _, triangle in triangles], dtype=np.float32).astype(float)
                bounds = np.array((reference[:, :, :3].min(axis=(0, 1)), reference[:, :, :3].max(axis=(0, 1))))
                error = float(np.abs(bounds - np.array(row['bounds'])).max())
                row['bounds_error'] = error
                row['mapping'] = 'bounds_verified' if error <= .01 else 'bounds_mismatch'
                if authored or (row['current'] > len(triangles) and row['dry'] == len(triangles)):
                    restored = np.frombuffer(raw, VERTEX, row['dry'] * 3, row['dry_offset'])
                    restored = np.concatenate((restored['xyz'], restored['uv']), axis=1).reshape(-1, 3, 5).astype(float)
                    match, difference = triangle_match(restored, reference)
                    row.update(dry_matches_source=match, dry_max_error=difference)
                    if authored:
                        row['prepared_matches_source'] = match
            except (AssertionError, KeyError, ValueError, struct.error, IndexError) as exc:
                row['mapping_error'] = str(exc)
    output.mkdir(parents=True, exist_ok=True)
    (output / 'source-objects.json').write_text(json.dumps(rows, indent=2) + '\n')
    remaining = [r for r in rows if not r['inactive_sky_copy'] and r.get('excess_triangles', 0) > 0]
    remaining.sort(key=lambda r: r['excess_triangles'], reverse=True)
    (output / 'remaining.json').write_text(json.dumps(remaining, indent=2) + '\n')
    large = [r for r in remaining if r['excess_triangles'] >= 200]
    (output / 'major-cases.json').write_text(json.dumps(large, indent=2) + '\n')
    grouped = collections.defaultdict(list)
    for row in remaining:
        grouped[row['stage'], row['category'], row['type'], row['lod']].append(row)
    families = [dict(stage=key[0], category=key[1], type=key[2], lod=key[3], objects=[r['object'] for r in group],
                     current=sum(r['current'] for r in group), native=sum(r['native_triangles'] for r in group),
                     excess=sum(r['excess_triangles'] for r in group),
                     source_exact_reconstruction=all(r.get('dry_matches_source', False) for r in group))
                for key, group in grouped.items()]
    families.sort(key=lambda family: family['excess'], reverse=True)
    (output / 'families.json').write_text(json.dumps(families, indent=2) + '\n')
    summary = {}
    for stage in (1, 2, 3, 5, 6):
        bank = [r for r in rows if r['stage'] == stage]
        active = [r for r in remaining if r['stage'] == stage]
        summary[stage] = dict(objects=len(bank), mapping=dict(collections.Counter(r['mapping'] for r in bank)),
                              inflated_objects=len(active), excess_triangles=sum(r['excess_triangles'] for r in active),
                              large_cases=sum(r['excess_triangles'] >= 200 for r in active),
                              source_exact_reconstruction=sum(r.get('dry_matches_source', False) for r in active))
    (output / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    other_banks(source_directory, assets, output)
    print(json.dumps(summary, indent=2))
    for row in remaining[:50]:
        print({k: row.get(k) for k in ('stage', 'object', 'category', 'type', 'lod', 'current', 'native_triangles',
                                      'excess_triangles', 'dry', 'mapping', 'dry_matches_source', 'bounds_error')})


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--inventory', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    audit(args.source, args.assets, args.inventory, args.out)
