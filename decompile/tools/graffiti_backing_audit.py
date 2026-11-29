#!/usr/bin/env python3
"""Find nearby city surfaces intersecting paint, including trim and both LODs.

This is a candidate finder, not an automatic offset generator. Separate
foreground objects can legitimately cover paint; review each hit before
changing a placement. Geometry comes only from the user's prepared assets.
"""
import argparse
import json
from pathlib import Path
import sys

import numpy as np
from graffiti_surface_audit import backing_gap, detached_selections, fingerprint, paint_rows, selections, shadow_selections, STAGES
from jgs_instances import expand_world_vertices
from stage_visibility_assets import load


def city_surfaces(path, selection, offset):
    data, objects, batches, vertices, indices = load(path)
    key, records = selection
    if fingerprint(data, batches) != key:
        raise ValueError(f'{path}: unsupported geometry fingerprint')
    shadow_sets, shadow_offset = shadow_selections()
    detached = next((rows for bank, rows in detached_selections().values() if bank == key), [])
    passes = ([(r[:6], r[6] or offset) for r in records],
              [(r, shadow_offset) for r in shadow_sets.get(key, [])],
              [(r[:6], r[6]) for r in detached])
    # Shared near/far vertices move once in each production load pass.
    for corrections in passes:
        moved = set()
        for (oi, bi, start, first, alias, flags), distance in corrections:
            assert not objects[oi][6] & 4
            vo, io, nv, ni, tex, fl = batches[bi]
            address = vo+first
            if address in moved:
                continue
            t = vertices[vo+indices[io+start:io+start+3]].astype(np.float32)
            n = np.cross(t[1]-t[0], t[2]-t[0]);n /= np.linalg.norm(n)
            vertices[address:address+4] = vertices[address:address+4].astype(np.float32)+n*np.float32(distance)
            moved.add(address)
    batches, vertices = expand_world_vertices(data, objects, batches, vertices)
    triangles = [];metadata = []
    for oi, obj in enumerate(objects):
        if obj[6] & 1:  # Sky cannot be a graffiti backing.
            continue
        for bi in range(obj[4], obj[4]+obj[5]):
            vo, io, nv, ni, tex, flags = batches[bi]
            t = vertices[vo+indices[io:io+ni].reshape(-1, 3)]
            triangles.extend(t)
            metadata.extend((oi, obj[7], bool(obj[6] & 2), bi, ti, tex, flags) for ti in range(len(t)))
    t = np.array(triangles)
    normals = np.cross(t[:, 1]-t[:, 0], t[:, 2]-t[:, 0])
    length = np.linalg.norm(normals, axis=1)
    normals /= np.maximum(length, 1e-30)[:, None]
    return dict(triangles=t, metadata=np.array(metadata), normals=normals, valid=length>1e-8,
                low=t.min(1), high=t.max(1), key=f'{key:08x}')


def inspect_paint(row, surfaces, distance=2.):
    """Keep overlapping polygon distances, not whole-triangle plane extrema."""
    paint = row['adjusted'];original = row['original']
    low, high = paint.min((0, 1)), paint.max((0, 1))
    near = surfaces['valid'] & (surfaces['high'] >= low-distance).all(1) & \
           (surfaces['low'] <= high+distance).all(1)
    ids = np.flatnonzero(near);t = surfaces['triangles'][ids]
    meta = surfaces['metadata'][ids];normals = surfaces['normals'][ids]
    matches = {}
    for pi, p in enumerate(paint):
        n = np.cross(p[1]-p[0], p[2]-p[0]);length = np.linalg.norm(n)
        if length < 1e-8:
            continue
        n /= length
        facing = normals @ n
        # Back-facing one-sided geometry cannot obscure the front of paint.
        eligible = ((facing > .0001) | ((meta[:, 6] & 2) != 0)) & \
                   (t.max(1) >= p.min(0)-distance).all(1) & (t.min(1) <= p.max(0)+distance).all(1)
        for si in np.flatnonzero(eligible):
            gap = backing_gap(p, t[si], n)
            if gap is None or gap[0] > distance or gap[1] < -distance:
                continue
            old = backing_gap(original[pi], t[si], n)
            oi, source, far, bi, ti, tex, flags = map(int, meta[si])
            key = oi, bi
            if key not in matches:
                matches[key] = dict(object=oi, source=source, far=bool(far), batch=bi, texture=tex,
                                    flags=flags, minimum=gap[0], maximum=gap[1], faces=set(),
                                    paint_triangles=set(), negative_faces=set(), negative_paint=set(),
                                    overlap_area=0., minimum_normal_dot=1., original_minimum=gap[0])
            m = matches[key]
            m['minimum'] = min(m['minimum'], gap[0]);m['maximum'] = max(m['maximum'], gap[1])
            m['original_minimum'] = min(m['original_minimum'], old[0] if old else gap[0])
            m['faces'].add(ti);m['paint_triangles'].add(pi);m['overlap_area'] += gap[2]
            m['minimum_normal_dot'] = min(m['minimum_normal_dot'], float(facing[si]))
            if gap[0] < -.002:
                m['negative_faces'].add(ti);m['negative_paint'].add(pi)
    for m in matches.values():
        for k in ('faces', 'paint_triangles', 'negative_faces', 'negative_paint'):
            m[k] = sorted(m[k])
    return dict(**{k: row[k] for k in ('stage', 'ordinal', 'chain', 'index', 'kind')},
                translation=(paint-original).mean((0, 1)).tolist(),
                surfaces=list(matches.values()))


def scan(assets, dumps):
    selections_by_stage, offset = selections();cities = []
    for stage in STAGES:
        surfaces = city_surfaces(assets/f'stage{stage}.jgs', selections_by_stage[stage], offset)
        rows = paint_rows(dumps/f'paint{stage}-before.bin')
        result = [inspect_paint(row, surfaces) for row in rows]
        cities.append(dict(stage=stage, key=surfaces['key'], triangles=len(surfaces['triangles']), rows=result))
        print(f'Stage {stage}: {len(rows)} targets, {sum(any(m["negative_faces"] for m in r["surfaces"]) for r in result)} overlap candidates', flush=True)
    return dict(cities=cities, targets=sum(len(c['rows']) for c in cities))


def verify_review(report, review):
    """Fail on an uncleared certified backing or an unreviewed intersection.

    Keep foreground occlusion explicit, rather than requiring every
    projected surface in a scene to lie behind the paint.
    """
    rows = {(c['stage'], r['ordinal']): r for c in report['cities'] for r in c['rows']}
    decisions = {(r['stage'], r['ordinal'], s['batch']): s['action']
                 for r in review['reviewed_candidates'] for s in r['surfaces']}
    for r in review.get('additional_occluders', []):
        decisions[r['stage'], r['ordinal'], r['batch']] = 'preserve_occlusion'
    retained = {(r['stage'], r['record']) for r in review['lod_records']}
    errors = []
    for fix in review['offsets']:
        row = rows[fix['stage'], fix['ordinal']]
        distance = np.linalg.norm(row['translation'])
        if abs(distance-fix['offset']) > .0005:
            errors.append(dict(stage=fix['stage'], ordinal=fix['ordinal'], reason='incorrect translation'))
        for bi in fix['batches']:
            matches = [s for s in row['surfaces'] if s['batch'] == bi]
            if not matches or min(s['minimum'] for s in matches) < fix['minimum_clearance']:
                errors.append(dict(stage=fix['stage'], ordinal=fix['ordinal'], batch=bi,
                                   reason='backing clearance not certified'))
    for (stage, ordinal), row in rows.items():
        for s in row['surfaces']:
            if not s['negative_faces']:
                continue
            action = decisions.get((stage, ordinal, s['batch']))
            if action == 'keep_near' and s['far'] and (stage, s['source']) in retained:
                continue
            if action == 'preserve_occlusion':
                continue
            errors.append(dict(stage=stage, ordinal=ordinal, batch=s['batch'], reason='unresolved intersection'))
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    parser.add_argument('dumps', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--review', type=Path, help='Check an explicit reviewed correction/occlusion ledger')
    args = parser.parse_args()
    result = scan(args.assets, args.dumps)
    if args.review:
        result['review_errors'] = verify_review(result, json.loads(args.review.read_text()))
    args.out.write_text(json.dumps(result, indent=2)+'\n')
    return int(bool(result.get('review_errors')))


if __name__ == '__main__':
    sys.exit(main())
