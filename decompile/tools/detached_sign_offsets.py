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
from audit_wall_shadows import overlap as projected_overlap
from sign_offset_assets import calibrate as sign_calibrate, coverage, sphere
from stage_visibility_assets import load, movable_objects

OFFSET = .5
MAX_OFFSET = 2.25
CLEARANCE = .25
STAGES = (1, 2, 3, 5, 6)


def normal(t):
    n = np.cross(t[1]-t[0], t[2]-t[0])
    return n/np.linalg.norm(n)


def benten_track_strips(objects, batches, ids, refs, ts, nearby, groups, visibility):
    """The red strips are complete, horizontal source quads with their own
    inset occluders. The two outer strips continue under shipping containers."""
    rows = []
    _, no, nc = struct.unpack_from('<4sII', visibility)
    for oi in (874, 875, 876):
        obj = objects[oi]
        bi = obj[4]
        vo, _, nv, ni, tex, flags = batches[bi]
        assert obj[5:7] == (1, 0) and (nv, ni, tex, flags) == (4, 6, 111, 2)
        assert sum(o[7] == obj[7] for o in objects) == 1
        assert all(b == bi or v+n <= vo or v >= vo+nv
                   for b, (v, _, n, *_) in enumerate(batches))
        own = refs[:, 0] == oi
        quads = ts[own]
        assert len(quads) == 2 and set(ids[own].ravel()) == set(range(vo, vo+4))
        assert all(np.array_equal(normal(t), [0, 1, 0]) for t in quads)
        low, high = quads.min((0, 1)), quads.max((0, 1))
        offset = .125
        assert np.all(np.linalg.norm(quads+[0, offset, 0]-groups[oi][0], axis=2) <= groups[oi][1])
        bed = ts[(refs[:, 0] == 1332) & np.isin(refs[:, 1], (2323, 2324))]
        proofs = [coverage(t, bed, .01, .02) for t in quads]
        assert min(p[0] for p in proofs) > .999
        gaps = [g for p in proofs for g in p[2]]
        # Only the abutting track slope and an existing wall intersection
        # touch the upper side. Clip to the *actual* footprint at the ends.
        contact = 0.
        for si in nearby(quads):
            if refs[si, 0] == oi:
                continue
            for t in quads:
                hit = projected_overlap(t, normal(t), ts[si], offset+.25)
                if hit and hit[2] >= 0:
                    assert refs[si, 0] in (114, 1334) and hit[1] <= 0
                    contact += hit[0]
        assert contact < 2.
        occs = []
        for j in range(nc):
            off = 36+no*24+j*80
            owner, count = struct.unpack_from('<2H', visibility, off+76)
            assert count >> 3 != oi+1
            if owner != oi:
                continue
            points = np.array(struct.unpack_from('<12f', visibility, off)).reshape(4, 3)
            assert count == 4 and np.all(points[:, 1] == low[1])
            assert np.allclose(points.min(0), low+[2, 0, 2], atol=.001, rtol=0)
            assert np.allclose(points.max(0), high-[2, 0, 2], atol=.001, rtol=0)
            occs.append(j)
        assert len(occs) == 1
        rows.append(dict(object=oi, batch=bi, flags=flags, offset=offset,
                         coverage_min=min(p[0] for p in proofs), gap=[min(gaps), max(gaps)],
                         edge_contact_area=contact, occluder=occs[0]))
    return rows


def opaque_benten_back(bank, data, face_vertices):
    """The Benten backing uses a cutout atlas. Verify the actual UV patch,
    including bilinear neighbors, both authored mips and all vertex alphas."""
    records = np.frombuffer(data, dtype=[('uv', '<f4', 2), ('rgba', '<u4'), ('pos', '<f4', 3)],
                            offset=struct.unpack_from('<I', data, 36)[0], count=struct.unpack_from('<I', data, 16)[0])
    samples = records[face_vertices.ravel()]
    if len(samples) != 6 or np.any((samples['rgba'] >> 24) != 255):
        return False
    lo, hi = samples['uv'].min(0), samples['uv'].max(0)
    texdir = struct.unpack_from('<I', data, 24)[0]
    w, h, _, _, clut, base = struct.unpack_from('<4H2I', data, texdir+16*175)
    alpha = np.frombuffer(data, np.uint8, 1024, clut).reshape(-1, 4)[:, 3]
    mip_path = bank.with_suffix('.jgm')
    if not mip_path.is_file():
        return False
    mips = mip_path.read_bytes()
    magic, _, _, count, _, directory, pixels, _ = struct.unpack_from('<4s7I', mips)
    if magic != b'JGM2':
        return False
    levels = [(data, base)]
    for i in range(count):
        tex, mw, mh, n, _, a, b, *_ = struct.unpack_from('<4H6I', mips, directory+32*i)
        if (tex, mw, mh, n) == (175, w, h, 2):
            levels.extend([(mips, pixels+a), (mips, pixels+b)])
            break
    if len(levels) != 3:
        return False
    for blob, start in levels:
        indices = np.frombuffer(blob, np.uint8, w*h, start).reshape(h//8, w//16, 8, 16)
        raster = indices.transpose(0, 2, 1, 3).reshape(h, w)
        x0, y0 = np.floor(lo*[w, h]-.5).astype(int)
        x1, y1 = np.ceil(hi*[w, h]-.5).astype(int)
        patch = raster[np.arange(y0, y1+1)[:, None] % h, np.arange(x0, x1+1) % w]
        if np.any(alpha[patch] != 255):
            return False
        w, h = w//2, h//2
    return True


def benten_billboards(bank, data, objects, batches, ids, refs, ts, nearby,
                     groups, visibility, touched):
    """Check the poster row and both mirrored billboard panels after the
    ordinary quarter-unit sign correction. Each row addresses one independent
    quad. Their backing and material also occur elsewhere on these buildings."""
    rows = []
    _, no, nc = struct.unpack_from('<4sII', visibility)
    for oi, bi, first, tex in ((404, 1168, 0, 161), (404, 1169, 0, 174),
                               (404, 1170, 0, 177), (1295, 2262, 0, 143),
                               (1295, 2262, 2, 143)):
        trio = oi == 404
        offset = 1.5 if trio else 1.75
        vo, _, _, _, material, flags = batches[bi]
        start, count = objects[oi][4:6]
        assert material == tex and start <= bi < start+count
        chosen = (refs[:, 1] == bi) & np.isin(refs[:, 2], (first, first+1))
        quads = ts[chosen]
        assert len(quads) == 2
        used = set(ids[chosen].ravel())
        vertex = min(used)-vo
        assert used == set(range(vo+vertex, vo+vertex+4))
        assert used.intersection(touched) == (used if trio else set())
        assert not np.any(np.isin(ids[~chosen], list(used)))
        assert all(b == bi or v+n <= min(used) or v > max(used)
                   for b, (v, _, n, *_) in enumerate(batches))
        n = normal(quads[0])
        assert normal(quads[1]) @ n > .999999
        backing_batch, faces = (1169, (2, 3)) if trio else (1146, (4, 5))
        back = (refs[:, 1] == backing_batch) & np.isin(refs[:, 2], faces)
        assert back.sum() == 2
        if not trio:
            # The two wall faces behind the scoreboard sample an opaque patch
            # of an otherwise cutout building atlas.
            assert batches[backing_batch][4:] == (175, 1)
            assert opaque_benten_back(bank, data, ids[back])
        proofs = [coverage(t, ts[back], .1, 1.) for t in quads]
        assert min(p[0] for p in proofs) >= .99999
        gaps = [x for proof in proofs for x in proof[2]]
        assert min(gaps) > (.66 if trio else .19)
        for si in nearby(quads):
            if chosen[si]:
                continue
            for t in quads:
                hit = projected_overlap(t, n, ts[si], offset+CLEARANCE)
                assert not hit or hit[2] < 0, 'Poster would approach foreground geometry'
        # The row's JVO occluder belongs to the black mounting board and
        # stays on it. Verify that none of the moving art supports a polygon.
        for j in range(nc):
            loc = 36+no*24+j*80
            owner, count = struct.unpack_from('<2H', visibility, loc+76)
            if owner == oi or count >> 3 == oi+1:
                pts = np.array(struct.unpack_from('<12f', visibility, loc)).reshape(4, 3)[:count & 7]
                assert np.max((pts-quads[0, 0]) @ n) < -.5
        moved = quads.astype(np.float32)+np.float32(offset)*normal(quads[0].astype(np.float32))
        center, radius = groups[oi]
        assert np.all(np.linalg.norm(moved-center, axis=2) <= radius)
        rows.append(dict(object=oi, batch=bi, triangles=[first, first+1], vertex=int(vertex),
                         flags=flags, offset=offset, backing_batch=backing_batch,
                         before=[min(gaps), max(gaps)], coverage_min=min(p[0] for p in proofs)))
    return rows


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
        solid = (refs[nearby_ids, 5] & 1) == 0
        billiards = (stage, key, oi, bi, tex, flags) == (3, 0xc316e3f8, 1292, 2259, 10, 8)
        coverage_required = .995
        if billiards:
            # This single two-triangle valance has a 0.13-unit overhang.
            # Its backing is drawn in the later cutout pass, even though
            # the texture is opaque across these two specific faces.
            ref = refs[nearby_ids]
            back = (ref[:, 0] == 390) & (ref[:, 1] == 1146) & np.isin(ref[:, 2], [46, 47])
            if batches[1146][4:] != (175, 1) or not opaque_benten_back(bank, data, ids[nearby_ids[back]]):
                continue
            solid |= back
            coverage_required = .967
        near = nearby_ids[same_facing & (refs[nearby_ids, 3] == 0) &
                          (refs[nearby_ids, 4] != o[7]) & solid]
        proofs = [coverage(t, ts[near], .002, .5) for t in chosen]
        if min(x[0] for x in proofs) < coverage_required:
            continue
        used = sorted({int(near[k]) for proof in proofs for k in proof[1]})
        if billiards and used != nearby_ids[back].tolist():
            continue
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
        p['coverage_required'] = coverage_required
        gaps = [g for proof in proofs for g in proof[2]]
        p['gap'] = [min(gaps), max(gaps)]
        p['backing_source'] = source
        p['backing_triangles'] = refs[used, :3].tolist()
        p['backing_vertices'] = sorted(set(map(int, ids[used].ravel())))
        # Some authored coarse facades protrude through the sign. Size this
        # correction from all overlapping backing triangles, not from the
        # near mesh alone. Fixed quarter-unit steps keep a positive margin.
        # Half a unit still leaves tied PSP depth samples at distant
        # storefront views; one unit clears the photographed valance.
        required = 1.0 if billiards else OFFSET
        for si in nearby_ids[solid]:
            if refs[si, 4] != source or ns[si] @ n <= .9999:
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
        for si, solid_face in zip(nearby_ids, solid):
            if refs[si, 4] == o[7]:
                continue  # own exact LOD counterpart; original proof covers own geometry
            if billiards:
                # The strip projects past the wall at its edge. Include
                # oblique trim when checking the space it would move through.
                for tri in chosen:
                    hit = projected_overlap(tri, n, ts[si], offset+CLEARANCE)
                    if hit and hit[2] >= 0:
                        reasons.append('foreground trim in the valance offset path')
            dot = ns[si] @ n
            if abs(dot) <= .9999:
                continue
            face = ts[si] if dot > 0 else ts[si, ::-1]
            overlap = [coverage(t, np.array([face]), -4., 4.) for t in chosen]
            if max(q[0] for q in overlap) <= .001:
                continue
            if refs[si, 4] == source and dot > 0 and solid_face:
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
    posters = benten_billboards(bank, data, objects, batches, ids, refs, ts, nearby,
                                groups, visibility, touched) if stage == 3 and key == 0xc316e3f8 else []
    records.extend([p['object'], p['batch'], p['triangles'][0]*3, p['vertex'], 0, p['flags'], p['offset']]
                   for p in posters)
    tracks = benten_track_strips(objects, batches, ids, refs, ts, nearby, groups, visibility) if (
        stage == 3 and key == 0xc316e3f8) else []
    records.extend([p['object'], p['batch'], 0, 0, 0, p['flags'], p['offset']] for p in tracks)
    return dict(stage=stage, key=key, bank_sha256=hashlib.sha256(data).hexdigest(), offset=OFFSET, track_strips=tracks, billboards=posters,
                candidates=len(candidates), records=records, panels=panels, rejected=rejected)


def emit(reports):
    out = '/* Generated by detached_sign_offsets.py: cross-object backing and both LODs certified. */\n'
    for r in reports:
        if r['records']:
            out += f'static const StageSignOffset stage{r["stage"]}_detached_offsets[]={{\n'
            out += ''.join('    {'+','.join(map(str, row[:6]))+','+
                           (f'{row[6]:.2f}' if round(row[6], 2) == row[6] else str(row[6]))+'f},\n'
                           for row in r['records'])+'};\n'
    out += 'static const StageSignSet stage_detached_sets[]={\n'
    out += ''.join(f'    {{0x{r["key"]:08x}u,{len(r["records"])},stage{r["stage"]}_detached_offsets,{len(r["track_strips"])}}},\n'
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
        print(f'Stage {stage}: {len(row["panels"])} detached signs, {len(row["billboards"])} billboard panels and {len(row["track_strips"])} track strips adjusted; '
              f'{len(row["rejected"])} signs retained for clearance', flush=True)
    args.out.write_text(emit(rows));args.report.write_text(json.dumps(rows, indent=2)+'\n')


if __name__ == '__main__':
    main()
