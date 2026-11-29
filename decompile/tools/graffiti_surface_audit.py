#!/usr/bin/env python3
"""Check city paint against shifted signs and the uphill construction fence.

Read prepared assets, never change them. Use the production C transforms for
both authored and corrected paint, and the runtime sign-selection records.
Intersect triangles in the sign plane so unrelated nearby faces do not count.
The JSON contains identities, index references and measurements, not geometry.
This is a geometric regression check, not a substitute for PSP visual testing.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

import numpy as np
from pink_sign_depth_assets import area, fingerprint, split
from stage_visibility_assets import load

ROOT = Path(__file__).resolve().parents[2]
STAGES = (1, 2, 3, 5, 6)


def surface_records(body):
    rows = []
    for text in re.findall(r'\{([0-9,.f]+)\}', body):
        fields = text.split(',')
        assert len(fields) in (6, 7)
        distance = float(fields[6].removesuffix('f')) if len(fields) == 7 else 0.
        rows.append(tuple(map(int, fields[:6])) + (distance,))
    return rows


def selections():
    source = (ROOT / 'psp/src/stage_sign_offset_data.inc').read_text()
    sets = {}
    for key, count, stage in re.findall(r'\{0x([0-9a-f]+)u,(\d+),stage(\d+)_sign_offsets\}', source):
        body = re.search(r'stage' + stage + r'_sign_offsets\[\]=\{(.*?)\n\};', source, re.S)[1]
        rows = surface_records(body)
        assert len(rows) == int(count)
        sets[int(stage)] = (int(key, 16), rows)
    assert set(sets) == set(STAGES)
    header = (ROOT / 'psp/src/stage_sign_offsets.h').read_text()
    offset = float(re.search(r'#define STAGE_SIGN_OFFSET ([.0-9]+)f', header)[1])
    return sets, offset


def paint_rows(path):
    data = path.read_bytes();at = 4;rows = []
    for ordinal in range(struct.unpack_from('<I', data)[0]):
        h = struct.unpack_from('<8I', data, at);at += 32
        vertices = np.frombuffer(data, '<f4', count=h[5]*6, offset=at).reshape(-1, 6).astype(float)
        at += h[5]*24
        rows.append(dict(ordinal=ordinal, stage=h[0], chain=h[1], index=h[2], kind=h[4],
                         original=vertices[:, :3].reshape(-1, 3, 3),
                         adjusted=vertices[:, 3:].reshape(-1, 3, 3)))
    assert at == len(data)
    return rows


def shadow_selections():
    source = (ROOT / 'psp/src/stage_shadow_offset_data.inc').read_text()
    result = {}
    for key, count, stage in re.findall(r'\{0x([0-9a-f]+)u,(\d+),stage(\d+)_shadow_offsets\}', source):
        body = re.search(r'stage' + stage + r'_shadow_offsets\[\]=\{(.*?)\n\};', source, re.S)[1]
        rows = [tuple(map(int, row.split(','))) for row in re.findall(r'\{([0-9,]+)\}', body)]
        assert len(rows) == int(count)
        result[int(key, 16)] = rows
    header = (ROOT / 'psp/src/stage_sign_offsets.h').read_text()
    offset = float(re.search(r'#define STAGE_SHADOW_OFFSET ([.0-9]+)f', header)[1])
    return result, offset


def detached_selections():
    source = (ROOT / 'psp/src/stage_detached_offset_data.inc').read_text()
    result = {}
    # The last field counts track strips within the same records array.
    for key, count, stage in re.findall(r'\{0x([0-9a-f]+)u,(\d+),stage(\d+)_detached_offsets(?:,\d+)?\}', source):
        body = re.search(r'stage' + stage + r'_detached_offsets\[\]=\{(.*?)\n\};', source, re.S)[1]
        rows = surface_records(body)
        assert len(rows) == int(count)
        result[int(stage)] = (int(key, 16), rows)
    declared = {int(stage) for stage in re.findall(r'StageSignOffset stage(\d+)_detached_offsets\[\]', source)}
    if result.keys() != declared:
        raise ValueError('Detached surface selection does not match its runtime table')
    return result


def overlap_gap(paint, surface, normal):
    """Signed paint/surface gaps over their projected overlapping polygon."""
    pn = np.cross(paint[1]-paint[0], paint[2]-paint[0]);length = np.linalg.norm(pn)
    if length < 1e-8:
        return None
    pn /= length
    if pn @ normal < .98:
        return None
    drop = int(np.argmax(abs(normal)));axes = [k for k in range(3) if k != drop]
    if abs(pn[drop]) < .1:
        return None
    poly = paint[:, axes].copy();clip = surface[:, axes].copy()
    a, b = clip[1]-clip[0], clip[2]-clip[0]
    if a[0]*b[1]-a[1]*b[0] < 0:
        clip = clip[::-1]
    for a, b in zip(clip, np.roll(clip, -1, axis=0)):
        poly, _ = split(poly, a, b)
        if len(poly) < 3:
            return None
    if area(poly) < 1e-4:
        return None
    points = np.zeros((len(poly), 3));points[:, axes] = poly
    points[:, drop] = (paint[0] @ pn - poly @ pn[axes])/pn[drop]
    gaps = (points-surface[0]) @ normal
    return float(gaps.min()), float(gaps.max()), float(area(poly))


def backing_gap(paint, surface, normal):
    """Clearance along the paint normal, including sloping raised trim.

    Intersect in an orthonormal paint-plane basis. Unlike the sign check,
    the backing need not be parallel: a bevel can intersect a flat decal.
    Edge-on/degenerate faces have no projected area in this comparison.
    """
    axis = np.eye(3)[int(np.argmin(abs(normal)))]
    u = np.cross(axis, normal);u /= np.linalg.norm(u)
    basis = np.array([u, np.cross(normal, u), normal])
    p, s = paint @ basis.T, surface @ basis.T
    pn = np.cross(p[1]-p[0], p[2]-p[0])
    sn = np.cross(s[1]-s[0], s[2]-s[0])
    if np.linalg.norm(pn) < 1e-8 or np.linalg.norm(sn) < 1e-8 or \
       abs(pn[2]) < np.linalg.norm(pn)*1e-6 or abs(sn[2]) < np.linalg.norm(sn)*1e-6:
        return None
    poly = p[:, :2].copy();clip = s[:, :2].copy()
    a, b = clip[1]-clip[0], clip[2]-clip[0]
    if a[0]*b[1]-a[1]*b[0] < 0:
        clip = clip[::-1]
    for a, b in zip(clip, np.roll(clip, -1, axis=0)):
        poly, _ = split(poly, a, b)
        if len(poly) < 3:
            return None
    if area(poly) < 1e-4:
        return None
    gaps = (p[0] @ pn-poly @ pn[:2])/pn[2]-(s[0] @ sn-poly @ sn[:2])/sn[2]
    return float(gaps.min()), float(gaps.max()), float(area(poly))


def construction_backing(row, objects, batches, vertices, indices, shifted):
    """Check both verified LODs of Shibuya source object 110, all paint layers.

    Include every face overlapping the paint within two units of its plane,
    including raised rails and bevels that the parallel-sign audit excludes.
    Do not treat the negative authored gaps as intentional hidden layers.
    """
    assert (row['stage'], row['ordinal'], row['chain'], row['index'], row['kind']) == (1, 54, 3, 17, 3)
    original, adjusted = row['original'], row['adjusted']
    normal = np.cross(original[0, 1]-original[0, 0], original[0, 2]-original[0, 0])
    normal /= np.linalg.norm(normal)
    owners = [(oi, o) for oi, o in enumerate(objects) if o[7] == 110]
    assert [oi for oi, o in owners] == [110, 1244] and owners[1][1][6] & 2
    matches = []
    for oi, obj in owners:
        for bi in range(obj[4], obj[4]+obj[5]):
            vo, io, nv, ni, texture, flags = batches[bi]
            triangles = vertices[vo+indices[io:io+ni].reshape(-1, 3)].copy()
            for sb, start, n, source, moved in shifted:
                if bi == sb:
                    triangles[start//3:start//3+2] = moved
            before = [];after = [];faces = set()
            for ti, surface in enumerate(triangles):
                for old, new in zip(original, adjusted):
                    gap = backing_gap(old, surface, normal)
                    if gap is None or gap[0] > 2 or gap[1] < -2:
                        continue
                    current = backing_gap(new, surface, normal)
                    if current is None:
                        raise ValueError('paint translation lost its projected backing overlap')
                    before.extend(gap[:2]);after.extend(current[:2]);faces.add(ti)
            if before:
                matches.append(dict(object=oi, far=bool(obj[6] & 2), batch=bi, texture=texture,
                                    triangles=sorted(faces), original_gap=[min(before), max(before)],
                                    current_gap=[min(after), max(after)]))
    assert matches
    return dict(minimum_required=.25, surfaces=matches,
                original_minimum=min(m['original_gap'][0] for m in matches),
                current_minimum=min(m['current_gap'][0] for m in matches))


def audit_city(stage, bank, rows, selection, offset, detached=None):
    data, objects, batches, vertices, indices = load(bank)
    key, records = selection
    if fingerprint(data, batches) != key:
        raise ValueError(f'{bank}: geometry does not match the runtime sign correction')
    surfaces = {}
    weighted = [(row[:6], row[6] or offset) for row in records]
    if detached is not None:
        extra_key, extra = detached
        assert extra_key == key
        weighted.extend((row[:6], row[6]) for row in extra)
    for (obj, bi, start, vertex, alias, flags), distance in weighted:
        vo, io, nv, ni, texture, actual_flags = batches[bi]
        assert actual_flags == flags and objects[obj][4] <= bi < objects[obj][4]+objects[obj][5]
        face = bi, start
        triangles = vertices[vo+indices[io+start:io+start+6].reshape(-1, 3)]
        # A detached correction can follow an earlier sign correction on
        # the same quad. Match the two float writes in city load order.
        current = (surfaces[face][4] if face in surfaces else triangles).astype(np.float32)
        n = np.cross(current[0, 1]-current[0, 0], current[0, 2]-current[0, 0])
        n /= np.linalg.norm(n)
        moved = (current+n*np.float32(distance)).astype(float)
        surfaces[face] = (bi, start, n.astype(float), triangles, moved)
    results = [];conflicts = [];misaligned = []
    for row in rows:
        original, adjusted = row['original'], row['adjusted']
        entry = {k: row[k] for k in ('ordinal', 'chain', 'index', 'kind')}
        entry['triangles'] = len(original)
        entry['translation'] = (adjusted-original).mean(axis=(0, 1)).tolist()
        entry['translation_error'] = float(np.max(abs(adjusted-original-entry['translation'])))
        matches = []
        for bi, start, n, source, moved in surfaces.values():
            if np.any(original.max(axis=(0, 1)) < source.min(axis=(0, 1))-.6) or \
               np.any(original.min(axis=(0, 1)) > source.max(axis=(0, 1))+.6):
                continue
            gaps = [];after = [];bad = []
            for ti, (old, new) in enumerate(zip(original, adjusted)):
                heights = (old-source[0, 0]) @ n
                if heights.min() > .6 or heights.max() < -.6:
                    continue
                for s, m in zip(source, moved):
                    before = overlap_gap(old, s, n)
                    current = overlap_gap(new, m, n)
                    if before is None or current is None:
                        continue
                    # An already-hidden source layer is not evidence that a
                    # later sign correction caused the conflict.
                    if before[0] < -.002:
                        continue
                    gaps.extend(before[:2]);after.extend(current[:2])
                    if current[0] < -.002:
                        bad.append(ti)
            if gaps:
                match = dict(batch=bi, index=start, original_gap=[min(gaps), max(gaps)],
                             current_gap=[min(after), max(after)], conflicting_triangles=sorted(set(bad)))
                matches.append(match)
                if bad:
                    conflicts.append(dict(stage=stage, ordinal=row['ordinal'], chain=row['chain'],
                                          index=row['index'], **{k: v for k, v in match.items() if k != 'index'},
                                          sign_index=start))
                # A separately certified backing correction may increase
                # clearance (e.g. a coarse facade ahead of its sign). Never
                # permit a sign shift to reduce the original paint gap.
                if max(a-b for a, b in zip(match['original_gap'], match['current_gap'])) > .002:
                    misaligned.append(dict(stage=stage, ordinal=row['ordinal'], chain=row['chain'],
                                           index=row['index'], batch=bi, sign_index=start))
        entry['shifted_signs'] = matches
        if stage == 1 and row['ordinal'] == 54:
            clearance = construction_backing(row, objects, batches, vertices, indices, surfaces.values())
            entry['backing_clearance'] = clearance
            if clearance['current_minimum'] < clearance['minimum_required']:
                conflicts.append(dict(stage=stage, ordinal=54, chain=3, index=17,
                                      backing_clearance=clearance['current_minimum']))
        results.append(entry)
    return dict(stage=stage, targets=len(rows), sign_quads=len(surfaces),
                bank_sha256=hashlib.sha256(data).hexdigest(), rows=results, conflicts=conflicts,
                misaligned=misaligned)


def audit(assets):
    sets, offset = selections()
    detached = detached_selections()
    with tempfile.TemporaryDirectory(prefix='jgr-graffiti-surface-') as tmp:
        tmp = Path(tmp);exe = tmp/'dump'
        strip = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
        subprocess.run(['cc', '-std=c11', '-O1', '-g', '-ffp-contract=off',
                        '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
                        '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs', '-Ipsp/src',
                        'psp/tests/citytags_surface_dump.c', 'psp/src/charpose.c',
                        'psp/src/object_graffiti.c', strip, '-lm', '-o', str(exe)], cwd=ROOT, check=True)
        reports = []
        for stage in STAGES:
            dump = tmp/f'paint{stage}.bin'
            subprocess.run([str(exe), str(assets/f'walltags{stage}.bin'), str(dump)], check=True)
            reports.append(audit_city(stage, assets/f'stage{stage}.jgs', paint_rows(dump),
                                      sets[stage], offset, detached.get(stage)))
    return dict(offset=offset, targets=sum(r['targets'] for r in reports), cities=reports,
                conflicts=[c for r in reports for c in r['conflicts']],
                misaligned=[c for r in reports for c in r['misaligned']])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    report = audit(args.assets.resolve())
    args.out.write_text(json.dumps(report, indent=2)+'\n')
    for r in report['cities']:
        print(f"Stage {r['stage']}: {r['targets']} graffiti targets, {len(r['conflicts'])} surface clearance failures, {len(r['misaligned'])} changed sign gaps")
    return int(bool(report['conflicts'] or report['misaligned']))


if __name__ == '__main__':
    sys.exit(main())
