#!/usr/bin/env python3
"""Certify immutable city decals against their own near/far model's backing.

Kogane warehouse roof strips slightly overhang their siding. The paired
strips have at most 0.1% uncovered projected area and the single strips
have at most 1%. Other decals require complete coverage.
"""
import argparse
import json
from collections import defaultdict
from pathlib import Path
import numpy as np
from stage_visibility_assets import load
from pink_sign_depth_assets import area, fingerprint, subtract

STAGES = (1, 2, 3, 5, 6)
# These Grind banks share the three completely backed decals, including the
# optional far-city layout whose other materials and visibility key differ.
GRIND_DECAL_KEYS = (0x9f2e9920, 0x9bc6fc33, 0xa761fbbb, 0x0fea543e, 0x3df74c48)


def coverage(triangle, support, edge_fraction=1e-6, max_gap=.5):
    n = np.cross(triangle[1]-triangle[0], triangle[2]-triangle[0])
    length = np.linalg.norm(n)
    if length < 1e-8:
        return True, None, 1.
    n /= length
    normals = np.cross(support[:, 1]-support[:, 0], support[:, 2]-support[:, 0])
    lengths = np.linalg.norm(normals, axis=1)
    normals /= np.maximum(lengths, 1e-30)[:, None]
    distances = np.einsum('sij,sj->si', triangle[None]-support[:, None, 0], normals)
    candidates = np.flatnonzero((lengths > 1e-8) &
        (np.einsum('ij,j->i', normals, n) > .9999) &
        (distances.min(1) >= .002) & (distances.max(1) <= max_gap) &
        (support.max(1) >= triangle.min(0)-max_gap).all(1) &
        (support.min(1) <= triangle.max(0)+max_gap).all(1))
    axes = [k for k in range(3) if k != int(np.argmax(abs(n)))]
    polygon = triangle[:, axes]
    pieces = [polygon]; gaps = []
    for si in candidates:
        before = sum(area(p) for p in pieces)
        pieces = [q for p in pieces for q in subtract(p, support[si][:, axes])]
        if sum(area(p) for p in pieces) < before-1e-6:
            gaps.extend([float(distances[si].min()), float(distances[si].max())])
        if not pieces:
            break
    total = area(polygon)
    missing = sum(area(p) for p in pieces)
    return missing <= max(1e-5, total*edge_fraction), \
        ([min(gaps), max(gaps)] if gaps else None), 1.-missing/total


def grind_window_layers(objects, batches, vertices, indices):
    """Find source window fronts with a reflection sheet in their own placement and LOD."""
    groups = defaultdict(list)
    for obj in objects:
        groups[obj[7], bool(obj[6] & 2)].extend(range(obj[4], obj[4]+obj[5]))

    def faces(batch):
        vo, io, _, count, _, _ = batches[batch]
        return vertices[vo+indices[io:io+count].reshape(-1, 3)]

    selected = []
    for (owner, far), siblings in groups.items():
        # Original reflection colors. A window can be a sibling of its backing.
        def reflections(indices):
            return [faces(b) for b in indices
                    if batches[b][4] in (21, 22, 23) and not batches[b][5] & 1]
        common = reflections(siblings)
        for batch in siblings:
            texture, flags = batches[batch][4:]
            if texture in (21, 22, 23) or flags & 4:
                continue
            # The adjacent section of the same plaza block owns these two
            # glass sheets. All six faces have its backing at both LODs.
            extra = reflections(groups.get((8, far), ())) if batch in (78, 1094) else []
            if not common and not extra:
                continue
            support = np.concatenate(common+extra)
            triangles = faces(batch)
            edge = .61 if batch in (41, 1064) else .1
            proof = [coverage(t, support, edge_fraction=edge, max_gap=1.03) for t in triangles]
            matched = [gap for covered, gap, _ in proof if covered and gap]
            if not matched:
                continue
            # A positive run is a coplanar group with a verified backing.
            # Negative runs are original triangles drawn at ordinary depth.
            runs = []
            previous = None
            for t, (covered, gap, _) in zip(triangles, proof):
                plane = None
                if covered and gap:
                    n = np.cross(t[1]-t[0], t[2]-t[0])
                    n /= np.linalg.norm(n)
                    plane = np.r_[n, -n @ t[0]]
                if runs and ((plane is None and previous is None) or
                             (plane is not None and previous is not None and
                              np.linalg.norm(plane[:3]-previous[:3]) < 1e-5 and
                              abs(plane[3]-previous[3]) < .01)):
                    runs[-1] += 1 if plane is not None else -1
                else:
                    runs.append(1 if plane is not None else -1)
                    previous = plane
            selected.append(dict(batch=batch, texture=texture, source=owner, far=far, runs=runs,
                matched_faces=len(matched), faces=len(proof),
                gap=[min(g[0] for g in matched), max(g[1] for g in matched)]))
    eligible = set()
    for window in selected:
        first = 0
        for length in window['runs']:
            if length > 0:
                eligible.update((window['batch'], f) for f in range(first, first+length))
            first += abs(length)
    blockers = grind_foreign_window_blockers(objects, batches, vertices, indices, eligible)
    for window in selected:
        # A second building can intersect the space between this frame and its
        # own backing. Split only where these front-side exclusions change.
        refined, foreign = [], []
        first = 0
        for length in window['runs']:
            end = first+abs(length)
            while first<end:
                owners = blockers.get((window['batch'], first), ())
                last = first+1
                while last<end and blockers.get((window['batch'], last), ()) == owners:
                    last += 1
                refined.append((last-first) if length>0 else (first-last))
                foreign.append(owners)
                first = last
        window['runs'], window['blockers'] = refined, foreign
    return selected


def grind_foreign_window_blockers(objects, batches, vertices, indices, selected):
    """Find other buildings whose opaque reverse walls cover the exterior of a window."""
    by_batch = {}
    blockers = []
    object_ids = []
    for obj_id, obj in enumerate(objects):
        for batch in range(obj[4], obj[4]+obj[5]):
            vo, io, _, count, _, flags = batches[batch]
            faces = vertices[vo+indices[io:io+count].reshape(-1, 3)]
            by_batch[batch] = obj_id, faces
            if not flags & 1 and len(faces):
                blockers.append(faces)
                object_ids.extend([obj_id]*len(faces))
    if not blockers:
        return {}
    walls = np.concatenate(blockers)
    normals = np.cross(walls[:, 1]-walls[:, 0], walls[:, 2]-walls[:, 0])
    normals /= np.maximum(np.linalg.norm(normals, axis=1), 1e-30)[:, None]
    low, high = walls.min(1), walls.max(1)
    placements = np.array([objects[i][7] for i in object_ids])
    result = {}
    for batch, face in sorted(selected):
        obj, triangles = by_batch[batch]
        tri = triangles[face]
        normal = np.cross(tri[1]-tri[0], tri[2]-tri[0])
        length = np.linalg.norm(normal)
        if length < 1e-8:
            continue
        normal /= length
        candidates = np.flatnonzero(
            (placements != objects[obj][7]) & (np.einsum('ij,j->i', normals, normal) < -.9999) &
            ((low <= tri.max(0)+1.03) & (high >= tri.min(0)-1.03)).all(1))
        axes = np.arange(3) != np.argmax(abs(normal))
        polygon = tri[:, axes]
        total = area(polygon)
        # Several triangles or material slots may make up one blocking wall.
        # Count their union separately for each placement and each LOD.
        remaining = {}
        contributors = defaultdict(set)
        for i in candidates:
            gap = (walls[i]-tri[0]) @ normal
            if gap.min() < .002 or gap.max() > 1.03:
                continue
            other = object_ids[i]
            key = objects[other][7], bool(objects[other][6] & 2)
            wall = walls[i][:, axes]
            if total-sum(area(p) for p in subtract(polygon, wall)) <= max(1e-6, total*1e-5):
                continue
            contributors[key].add(other)
            pieces = remaining.get(key, [polygon])
            remaining[key] = [part for p in pieces for part in subtract(p, wall)]
        ids = set()
        for key, pieces in remaining.items():
            if total-sum(area(p) for p in pieces) >= total*.01:
                ids.update(contributors[key])
        if ids:
            result[batch, face] = tuple(sorted(ids))
    return result


def calibrate(path, stage):
    data, objects, batches, vertices, indices = load(path)
    roof_sources = {obj[7] for obj in objects if not obj[6] & 7 and any(
        batches[b][4:] == (80, 1) and batches[b][2:4] in ((8, 12), (4, 6))
        for b in range(obj[4], obj[4]+obj[5]))} if stage == 2 else set()
    selected = []; shifts = []; aliases = {}
    for oi, obj in enumerate(objects):
        if obj[6] & 5:
            continue
        opaque = []; siding = []; alpha = []
        for bi in range(obj[4], obj[4]+obj[5]):
            vo, io, nv, ni, texture, flags = batches[bi]
            if not ni:
                continue
            t = vertices[vo+indices[io:io+ni].reshape(-1, 3)]
            if flags & 1:
                alpha.append((bi, t))
            else:
                opaque.extend(t)
                if texture == 207 and flags == 0:
                    siding.extend(t)
        if not opaque or not alpha:
            continue
        support = np.asarray(opaque)
        for bi, triangles in alpha:
            vo, io, nv, ni, texture, flags = batches[bi]
            roof = bool(siding) and obj[7] in roof_sources and (nv, ni) in ((8, 12), (4, 6)) and \
                (texture, flags) == ((0, 5) if obj[6] & 2 else (80, 1))
            backing = np.asarray(siding) if roof else support
            edge = (.01 if nv == 4 else .001) if roof else 1e-6
            proof = [coverage(t, backing, edge) for t in triangles]
            if not all(p[0] for p in proof) or not any(p[1] for p in proof):
                continue
            gaps = [g for p in proof if p[1] for g in p[1]]
            selected.append(dict(object=oi, source=obj[7], far=bool(obj[6] & 2), batch=bi,
                texture=texture, flags=flags, triangles=len(triangles), roof=roof,
                gap=[min(gaps), max(gaps)], coverage=min(p[2] for p in proof)))
            if roof and nv == 8:
                for start in (0, 6):
                    ix = indices[io+start:io+start+6]
                    first = int(ix.min())
                    assert set(ix) == set(range(first, first+4))
                    assert set(ix).isdisjoint(indices[io+6:io+12] if start == 0 else indices[io:io+6])
                    alias = aliases.get(vo+first, 0)
                    shifts.append([oi, bi, start, first, alias, flags])
                    if not alias:
                        aliases[vo+first] = len(shifts)
    # Moving a quad must never move any unrelated opaque face or another prop.
    shifted = {batches[r[1]][0]+r[3]+j for r in shifts for j in range(4)}
    owners = {r[1] for r in shifts}
    for bi, (vo, io, nv, ni, _, _) in enumerate(batches):
        if bi not in owners:
            assert shifted.isdisjoint(vo+indices[io:io+ni]), (stage, bi)
    result = dict(stage=stage, key=fingerprint(data, batches), batches=len(batches),
                  decals=selected, shifts=shifts)
    if stage == 6:
        result['windows'] = grind_window_layers(objects, batches, vertices, indices)
    return result


def generate(assets, out, report):
    rows = [calibrate(assets/f'stage{s}.jgs', s) for s in STAGES]
    text = '/* Generated by stage_surface_depth_assets.py; certified immutable backing. */\n'
    for row in rows:
        stage = row['stage']; bits = [0]*((row['batches']+7)//8)
        for d in row['decals']:
            bits[d['batch']//8] |= 1 << (d['batch'] % 8)
        keys = [row['key']]
        if stage == 6 and row['key'] in GRIND_DECAL_KEYS:
            assert row['batches'] == 1795 and [d['batch'] for d in row['decals']] == [1564, 1580, 1596]
            keys = GRIND_DECAL_KEYS
        text += f'#define stage_decal_key_{stage} 0x{keys[0]:08x}u\n'
        text += f'static const unsigned char stage_decal_bits_{stage}[]={{\n'
        text += ''.join('    '+','.join(map(str, bits[i:i+32]))+',\n' for i in range(0, len(bits), 32))+'};\n'
        if stage == 2:
            roofs = [0]*len(bits)
            for decal in row['decals']:
                if decal['roof']:
                    b = decal['batch']
                    roofs[b//8] |= 1 << (b % 8)
            text += 'static const unsigned char stage_roof_bits_2[]={\n'
            text += ''.join('    '+','.join(map(str, roofs[i:i+32]))+',\n' for i in range(0, len(roofs), 32))+'};\n'
        if stage == 6:
            # The three existing completely backed paint overlays keep their
            # original bias and masked depth writes.
            offsets = [0]*row['batches']
            runs, foreign_offsets, foreign_objects = [0], [0], [0]
            foreign_sets = {(): 0}
            for window in sorted(row['windows'], key=lambda w: w['batch']):
                b = window['batch']
                if bits[b//8] & (1 << (b % 8)):
                    continue
                offsets[b] = len(runs)
                runs.extend(window['runs'])
                for group in window['blockers']:
                    group = tuple(group)
                    if group not in foreign_sets:
                        foreign_sets[group] = len(foreign_objects)
                        foreign_objects.extend([len(group), *group])
                    foreign_offsets.append(foreign_sets[group])
            for ctype, name, values in (('unsigned short', 'stage_window_first', offsets),
                                        ('unsigned short', 'stage_window_occluder_set', foreign_offsets),
                                        ('unsigned short', 'stage_window_occluders', foreign_objects),
                                        ('signed char', 'stage_window_run', runs)):
                text += f'static const {ctype} {name}[]={{\n'
                text += ''.join('    '+','.join(map(str, values[i:i+32]))+',\n' for i in range(0, len(values), 32))+'};\n'
    text += 'static const StageDecalBank stage_decal_banks[]={\n'
    text += ''.join(f'    {{stage_decal_key_{s},sizeof stage_decal_bits_{s},stage_decal_bits_{s}}},\n' for s in STAGES)
    if any(row['stage'] == 6 and row['key'] in GRIND_DECAL_KEYS for row in rows):
        for key in GRIND_DECAL_KEYS[1:]:
            text += f'    {{0x{key:08x}u,sizeof stage_decal_bits_6,stage_decal_bits_6}},\n'
    text += '};\n'
    (out/'stage_depth_data.inc').write_text(text)
    text = '/* Generated by stage_surface_depth_assets.py. Kogane near/far roof shadows only. */\n'
    for row in rows:
        if not row['shifts']:
            continue
        text += f'static const StageSignOffset stage{row["stage"]}_shadow_offsets[]={{\n'
        text += ''.join('    {'+','.join(map(str, r))+'},\n' for r in row['shifts'])+'};\n'
    text += 'static const StageSignSet stage_shadow_sets[]={\n'
    text += ''.join(f'    {{0x{r["key"]:08x}u,{len(r["shifts"])},stage{r["stage"]}_shadow_offsets}},\n'
                    for r in rows if r['shifts'])+'};\n'
    (out/'stage_shadow_offset_data.inc').write_text(text)
    report.write_text(json.dumps(rows, indent=2)+'\n')
    for row in rows:
        print(f'Stage {row["stage"]}: {len(row["decals"])} backed batches, {len(row["shifts"])} roof quads')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    args = parser.parse_args()
    generate(args.assets, args.out, args.report)
