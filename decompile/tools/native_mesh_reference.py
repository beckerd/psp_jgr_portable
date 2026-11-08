#!/usr/bin/env python3
"""Export independent Dreamcast triangle oracles for the runtime restoration.

Requires the user's extracted 1ST_READ.BIN/STAGE*.bin and prepared banks.
No original game geometry is embedded in source or test fixtures.
"""
import argparse
from pathlib import Path
import re
import struct

import ninjalib as nl
import stage_render_assets as sr
from street_prop_types import STAGES as PROP_STAGES


def load_source(directory, stage):
    source = object.__new__(sr.Source)
    source.exe = (directory / '1ST_READ.BIN').read_bytes()
    source.data = (directory / f'STAGE{stage}.bin').read_bytes()
    source.image = bytearray(sr.SB - sr.EB + len(source.data))
    source.image[:len(source.exe)] = source.exe
    source.image[sr.SB - sr.EB:] = source.data
    return source


def write_reference(output, stage, obj, transform, vertices, triangles):
    data = b''.join(struct.pack('<5f', *nl.xform(transform, vertices[index][0]), *uv)
                    for _, _, _, triangle in triangles for index, uv in triangle)
    (output / f'reference-{stage}-{obj}.bin').write_bytes(data)


def export(source_directory, assets, output):
    root = Path(__file__).resolve().parents[2]
    catalog = '\n'.join((root / 'psp/src' / name).read_text() for name in
                        ('stage_native_mesh_targets.inc', 'stage_native_mesh_more.inc'))
    targets = [tuple(int(x, 0) for x in row) for row in re.findall(
        r'\{(\d+),(\d+),(\d+),(\d+),(\d+),(\d+),(\d+),(0x[0-9a-f]+)u\}', catalog)]
    output.mkdir(parents=True, exist_ok=True)
    for stage in sorted({t[0] for t in targets}):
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
        if stage in PROP_STAGES:
            for config in (PROP_STAGES[stage], *PROP_STAGES[stage].get('extra_banks', ())):
                for record in source.records(config['tasktable'], config['sectors'],
                                             config['stride'], config['typecount']):
                    if record['pid'] in config['types']:
                        records[record['address']] = ('prop', record, config['modeltable'],
                                                       config.get('far_modeltable', 0))
        metadata = (assets / f'stage{stage}.jrs').read_bytes()
        header = struct.unpack_from('<4s7I', metadata)
        for sid, obj, record_id, flags, _, expected, _, address in targets:
            if sid != stage:
                continue
            if record_id:
                tag, record, near, far = records[address]
                placement = (nl.mmul(nl.placement_matrix(record['pos'], record['ang']),
                                    nl.mscale(*record['scale'])) if tag in ('extra', 'prop') else
                             sr.placement_for(stage, tag, record['pid'], record['pos'],
                                              record['ang'], record))
                entry = struct.unpack_from('<4H3fHHfI', metadata,
                                           32 + 16 * header[2] + 32 * (record_id - 1))
                assert entry[-1] == address
                first = entry[2] if flags & 2 else entry[0]
                model_root = source.words((far if flags & 2 else near) + record['pid'] * 4)[0]
                ordinal = obj - first
            else:
                assert stage == 2 and obj == 262
                model_root, placement, ordinal = 0x8cb7b250, nl.mtrans(0, 0, 0), 0
            nodes, vertices = [], {}
            for node, transform in sr.tree(source, model_root, placement):
                if not node['model'] or node['ev'] & 8:
                    continue
                vertex_list, polygon_list = source.words(node['model'], 2)
                vertices.update(nl.parse_vlist(source.image, vertex_list - sr.EB))
                triangles = nl.parse_plist(source.image, polygon_list - sr.EB)
                if triangles:
                    nodes.append((transform, dict(vertices), triangles))
            transform, vertices, triangles = nodes[ordinal]
            assert len(triangles) == expected, (stage, obj, len(triangles), expected)
            write_reference(output, stage, obj, transform, vertices, triangles)
            print(f'stage={stage} object={obj} native_triangles={expected}')

    # Standalone Grind Square light bank: original street-task dispatch,
    # distinct from the legacy city DYN model table. Sentinel stage 7 is
    # used only to name independent test references, never game geometry.
    source = load_source(source_directory, 6)
    objects = 0
    for record in source.records(0x8c20ae08, 81, 52, 36):
        if record['pid'] not in (*range(10), 13, 25, 34):
            continue
        model_root = source.words(0x8c20b37c + record['pid'] * 4)[0]
        placement = nl.mmul(nl.placement_matrix(record['pos'], record['ang']),
                           nl.mscale(*record['scale']))
        vertices = {}
        for node, transform in sr.tree(source, model_root, placement):
            if not node['model'] or node['ev'] & 8:
                continue
            vertex_list, polygon_list = source.words(node['model'], 2)
            vertices.update(nl.parse_vlist(source.image, vertex_list - sr.EB))
            triangles = nl.parse_plist(source.image, polygon_list - sr.EB)
            if triangles:
                write_reference(output, 7, objects, transform, vertices, triangles)
                objects += 1
    assert objects == 47, objects
    print(f'city_references={len(targets)} light_references={objects}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    export(args.source, args.assets, args.out)
