#!/usr/bin/env python3
"""Certify immutable city decals against their own near/far model's backing.

Kogane warehouse roof strips slightly overhang their siding. The paired
strips have at most 0.1% uncovered projected area and the single strips
have at most 1%. Other decals require complete coverage.
"""
import argparse
import json
from pathlib import Path
import numpy as np
from stage_visibility_assets import load
from pink_sign_depth_assets import area, fingerprint, subtract

STAGES = (1, 2, 3, 5, 6)
# These Grind banks share the three completely backed decals, including the
# optional far-city layout whose other materials and visibility key differ.
GRIND_DECAL_KEYS = (0x9f2e9920, 0x9bc6fc33, 0xa761fbbb, 0x0fea543e, 0x3df74c48)


def coverage(triangle, support, edge_fraction=1e-6):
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
        (distances.min(1) >= .002) & (distances.max(1) <= .5) &
        (support.max(1) >= triangle.min(0)-.5).all(1) &
        (support.min(1) <= triangle.max(0)+.5).all(1))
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
    return dict(stage=stage, key=fingerprint(data, batches), batches=len(batches),
                decals=selected, shifts=shifts)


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
