"""Certify standalone signs against backing in separate static city objects.

A sign must already pass the isolated-quad, material, alias and occluder
checks in sign_offset_assets. Require close positive backing in a different
near model, then check that model's distant geometry and other nearby faces.
Start with a half-unit spacer, increasing only where a coarse backing LOD
protrudes farther. Require a quarter-unit clearance ahead of both LODs.
Only bank identities, indices and material flags enter the runtime table.
"""
import argparse
import collections
import copy
import hashlib
import json
from pathlib import Path
import struct

import numpy as np
from sign_offset_assets import calibrate as sign_calibrate, coverage, sphere
from stage_visibility_assets import load, movable_objects

OFFSET = .5
MAX_OFFSET = 2.25
CLEARANCE = .25
STAGES = (1, 2, 3, 5, 6)


def normal(t):
    n = np.cross(t[1]-t[0], t[2]-t[0])
    return n/np.linalg.norm(n)


def survey(bank, sign_report):
    data, objects, batches, original, indices = load(bank)
    stage = sign_report['stage']
    # Account for corrections already applied earlier in the load sequence.
    vertices = original.copy()
    touched = set()
    for p in sign_report['panels']:
        vo, io, *_ = batches[p['batch']]
        ix = vo+np.array(p['vertices'])
        if not touched.intersection(ix):
            t = original[vo+indices[io+3*p['triangles'][0]:io+3*p['triangles'][0]+3]]
            vertices[ix] = (original[ix].astype(np.float32)+normal(t.astype(np.float32))*np.float32(sign_report['offset'])).astype(float)
        touched.update(ix)
    excluded = movable_objects(bank, data, objects, batches)
    ids, refs = [], []
    for oi, o in enumerate(objects):
        if oi in excluded or o[6] & 5:
            continue
        for bi in range(o[4], o[4]+o[5]):
            vo, io, _, ni, _, flags = batches[bi]
            if flags & 16:
                continue
            ix = vo+indices[io:io+ni].reshape(-1, 3)
            ids.extend(ix)
            refs.extend((oi, bi, j, o[6], o[7], flags) for j in range(len(ix)))
    ids, refs = np.array(ids), np.array(refs)
    ts = vertices[ids]
    ns = np.cross(ts[:, 1]-ts[:, 0], ts[:, 2]-ts[:, 0])
    ns /= np.maximum(np.linalg.norm(ns, axis=1)[:, None], 1e-20)
    low, high = ts.min(1), ts.max(1)
    grid = collections.defaultdict(set)
    cell = 100.
    for si in range(len(ts)):
        lo, hi = np.floor(low[si, [0, 2]]/cell).astype(int), np.floor(high[si, [0, 2]]/cell).astype(int)
        for x in range(lo[0], hi[0]+1):
            for z in range(lo[1], hi[1]+1):
                grid[x, z].add(si)
    def nearby(tris, pad=4.):
        lo, hi = tris.min((0, 1))-pad, tris.max((0, 1))+pad
        cells_lo, cells_hi = np.floor(lo[[0, 2]]/cell).astype(int), np.floor(hi[[0, 2]]/cell).astype(int)
        found = set()
        for x in range(cells_lo[0], cells_hi[0]+1):
            for z in range(cells_lo[1], cells_hi[1]+1):
                found.update(grid.get((x, z), ()))
        found = np.array(sorted(found), dtype=int)
        return found[np.all(high[found] >= lo, axis=1) & np.all(low[found] <= hi, axis=1)]
    visibility = bank.with_suffix('.jvo').read_bytes()
    magic, no, nc, key, _, _, nx, nz, ng = struct.unpack_from('<4sIIIiiIII', visibility)
    assert magic == b'JVO5' and key == sign_report['key'] and no == len(objects)
    go = 36+no*24+nc*80+nx*nz*128
    groups = {}
    for gi in range(ng):
        x, y, z, radius, first, count = struct.unpack_from('<4f2H', visibility, go+gi*20)
        for oi in struct.unpack_from('<'+'H'*count, visibility, go+ng*20+first*2):
            groups[oi] = np.array([x, y, z]), radius
    accepted, rejected = [], []
    source_indices = collections.Counter()
    for o in objects:
        source_indices[o[7], o[6]] += sum(batches[b][3] for b in range(o[4], o[4]+o[5]))
    candidates = [p for p in sign_report['rejected'] if
                  p['reasons'] == ['insufficient close same-facing backing'] and
                  source_indices[objects[p['object']][7], objects[p['object']][6]] == 6]
    for p in candidates:
        p = copy.deepcopy(p)
        oi, bi = p['object'], p['batch']
        o = objects[oi]
        vo, io, nv, ni, tex, flags = batches[bi]
        ix = vo+np.array(p['vertices'])
        if touched.intersection(ix):
            continue
        chosen = vertices[vo+indices[io+3*p['triangles'][0]:io+3*p['triangles'][0]+6].reshape(-1, 3)]
        n = normal(chosen[0])
        nearby_ids = nearby(chosen)
        same_facing = np.sum(ns[nearby_ids]*n, axis=1) > .9999
        near = nearby_ids[same_facing & (refs[nearby_ids, 3] == 0) &
                          (refs[nearby_ids, 4] != o[7]) & ((refs[nearby_ids, 5] & 1) == 0)]
        proofs = [coverage(t, ts[near], .002, .5) for t in chosen]
        if min(x[0] for x in proofs) < .995:
            continue
        used = sorted({int(near[k]) for proof in proofs for k in proof[1]})
        backing_sources = {int(refs[k, 4]) for k in used}
        if len(backing_sources) != 1:
            continue
        source = next(iter(backing_sources))
        # A detached sign is a complete one-quad source object. Its backing
        # is a larger model, never another standalone sign being moved.
        if source_indices[source, 0] <= 6:
            continue
        p.pop('reasons')
        p['coverage_min'] = min(x[0] for x in proofs)
        p['coverage_required'] = .995
        gaps = [g for proof in proofs for g in proof[2]]
        p['gap'] = [min(gaps), max(gaps)]
        p['backing_source'] = source
        p['backing_triangles'] = refs[used, :3].tolist()
        p['backing_vertices'] = sorted(set(map(int, ids[used].ravel())))
        # Some authored coarse facades protrude through the sign. Size this
        # correction from all overlapping backing triangles, not from the
        # near mesh alone. Fixed quarter-unit steps keep a positive margin.
        required = OFFSET
        for si in nearby_ids:
            if refs[si, 4] != source or refs[si, 5] & 1 or ns[si] @ n <= .9999:
                continue
            q = [coverage(t, ts[si:si+1], -4., 4.) for t in chosen]
            gaps = [g for proof in q if proof[0] > .001 for g in proof[2]]
            if gaps:
                required = max(required, CLEARANCE-min(gaps))
        offset = float(np.ceil(required*4)/4)
        p['offset'] = offset
        # Float writes must match the load-time path exactly.
        delta = normal(chosen[0].astype(np.float32))*np.float32(offset)
        moved = (original[ix].astype(np.float32)+delta).astype(float)
        moved_tris = (chosen.astype(np.float32)+delta).astype(float)
        reasons, backing_lods = [], []
        if offset > MAX_OFFSET:
            reasons.append('required spacer exceeds reviewed limit')
        for si in nearby_ids:
            if refs[si, 4] == o[7]:
                continue  # own exact LOD counterpart; original proof covers own geometry
            dot = ns[si] @ n
            if abs(dot) <= .9999:
                continue
            face = ts[si] if dot > 0 else ts[si, ::-1]
            overlap = [coverage(t, np.array([face]), -4., 4.) for t in chosen]
            if max(q[0] for q in overlap) <= .001:
                continue
            if refs[si, 4] == source and dot > 0 and not refs[si, 5] & 1:
                current = [coverage(t, np.array([face]), -4., 4.) for t in moved_tris]
                after = [g for q in current if q[0] > .001 for g in q[2]]
                if after and min(after) < CLEARANCE-.002:
                    reasons.append('backing LOD would still cover the sign')
                backing_lods.append(dict(object=int(refs[si, 0]), batch=int(refs[si, 1]),
                    triangle=int(refs[si, 2]), far=bool(refs[si, 3]),
                    before=[min(g for q in overlap for g in q[2]), max(g for q in overlap for g in q[2])],
                    after=[min(after), max(after)] if after else None))
            else:
                # Do not cross another sign or narrow its quarter-unit gap.
                if max(coverage(t, np.array([face]), -offset-CLEARANCE, -.002)[0]
                       for t in chosen) > .001:
                    reasons.append('unrelated foreground surface would be approached')
        p['backing_lods'] = backing_lods
        c, radius = sphere(original[vo:vo+nv])
        p['sphere_bounds_preserved'] = dict(
            object_sphere=bool(np.all(np.linalg.norm(moved-np.array(o[:3]), axis=1) <= o[3])),
            batch_sphere=bool(np.all(np.linalg.norm(moved-c, axis=1) <= radius)),
            visibility_group=bool(np.all(np.linalg.norm(moved-groups[oi][0], axis=1) <= groups[oi][1])),
            clip_spheres=bool(np.all(np.linalg.norm(moved-c, axis=1) <= radius)))
        p['grow_bounds'] = [k for k, ok in p['sphere_bounds_preserved'].items() if not ok]
        if not p['sphere_bounds_preserved']['visibility_group']:
            reasons.append('visibility_group exceeded')
        # Own-model fronts were not allowed to cross a face at +0.25;
        # recheck the full corrected path, including untextured trim.
        own = nearby_ids[refs[nearby_ids, 4] == o[7]]
        for si in own:
            if set(ids[si]).intersection(ix):
                continue
            dot = ns[si] @ n
            if abs(dot) <= .9999:
                continue
            face = ts[si] if dot > 0 else ts[si, ::-1]
            if max(coverage(t, np.array([face]), -offset-CLEARANCE, -.002)[0]
                   for t in chosen) > .001:
                reasons.append('own foreground trim would be approached')
        if reasons:
            p['reasons'] = sorted(set(reasons));rejected.append(p)
        else:
            accepted.append(p)
    # Include every shared near/far descriptor or retain the original pair.
    keys = {(p['batch'], batches[p['batch']][0]+p['vertices'][0]) for p in accepted}
    panels = []
    for p in accepted:
        if any((bi, batches[p['batch']][0]+p['vertices'][0]) not in keys for bi in p['alias_batches']):
            p['reasons'] = ['near/far storage alias lacks cross-object proof'];rejected.append(p)
        else:
            panels.append(p)
    panels.sort(key=lambda p: (p['batch'], p['triangles'][0]))
    shifted = {batches[p['batch']][0]+v for p in panels for v in p['vertices']}
    for p in panels:
        assert shifted.isdisjoint(p['backing_vertices']), 'Backing must remain stationary'
    records, aliases = [], {}
    for p in panels:
        first = batches[p['batch']][0]+p['vertices'][0]
        alias = aliases.get(first, 0)
        records.append([p['object'], p['batch'], p['triangles'][0]*3, p['vertices'][0], alias, p['flags'], p['offset']])
        if not alias:
            aliases[first] = len(records)
    return dict(stage=stage, key=key, bank_sha256=hashlib.sha256(data).hexdigest(), offset=OFFSET,
                candidates=len(candidates), records=records, panels=panels, rejected=rejected)


def emit(reports):
    out = '/* Generated by detached_sign_offsets.py: cross-object backing and both LODs certified. */\n'
    for r in reports:
        if r['records']:
            out += f'static const StageSignOffset stage{r["stage"]}_detached_offsets[]={{\n'
            out += ''.join('    {'+','.join(map(str, row[:6]))+f',{row[6]:.2f}f'+'},\n'
                           for row in r['records'])+'};\n'
    out += 'static const StageSignSet stage_detached_sets[]={\n'
    out += ''.join(f'    {{0x{r["key"]:08x}u,{len(r["records"])},stage{r["stage"]}_detached_offsets}},\n'
                   for r in reports if r['records'])
    return out+'};\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    args = parser.parse_args()
    rows = []
    for stage in STAGES:
        bank = args.assets/f'stage{stage}.jgs'
        row = survey(bank, sign_calibrate(bank));rows.append(row)
        print(f'Stage {stage}: {len(row["records"])} detached signs; {len(row["rejected"])} retained for clearance', flush=True)
    args.out.write_text(emit(rows));args.report.write_text(json.dumps(rows, indent=2)+'\n')


if __name__ == '__main__':
    main()
