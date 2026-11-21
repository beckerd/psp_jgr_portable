#!/usr/bin/env python3
"""Find wall faces close to a nearly parallel static city shadow-volume face.

Run with a prepared asset directory and an output directory. Use --stage and
--shadow-file to compare individual banks, including geometry dumped after load.
Reports contain source IDs, signed depth separation, sample points and eligible
camera sectors. Coverage is summed per triangle pair; LODs, overlapping sheets
and multiple placements may cover the same surface. An overlap is a candidate
for a moving-camera raster test, not a diagnosis of visible flicker.
"""
import argparse
import hashlib
import json
import math
import struct
from pathlib import Path

import numpy as np
from jgs_instances import expand_world_vertices
from stage_visibility_assets import fnv, load


def owner_info(path, raw, objects, batches):
    data = path.read_bytes()
    magic, stage, sectors, records, near_count, count, nb, key = struct.unpack_from('<4s7I', data)
    vertex_offset = struct.unpack_from('<I', raw, 36)[0]
    if (magic != b'JRS1' or count != len(objects) or nb != len(batches) or
            key != fnv(raw[:vertex_offset]) or len(data) != 32 + 16*sectors + 32*records):
        raise ValueError(f'{path} does not match the city mesh')
    pvs = [int.from_bytes(data[32+i*16:48+i*16], 'little') for i in range(sectors)]
    owners = [None]
    for i in range(records):
        row = struct.unpack_from('<4H3fHHfI', data, 32 + 16*sectors + 32*i)
        owners.append((row[7], row[8], row[9]))
    return stage, pvs, owners, key, near_count


def city_mesh(path, wall_y):
    raw, objects, batches, vertices, indices = load(path)
    stage, pvs, owners, key, near_count = owner_info(path.with_suffix('.jrs'), raw, objects, batches)
    # citysky_bind_stage marks these source roots at load time.
    sky_layout = {1: (1136, 1), 2: (1051, 2), 3: (1647, 2), 5: (497, 0), 6: (542, 0)}
    expected_count, sky_count = sky_layout.get(stage, (near_count, 0))
    if expected_count != near_count:
        raise ValueError(f'{path} does not match the runtime sky layout')
    sky_objects = range(near_count-sky_count, near_count)
    explicit_opaque = set()
    if stage == 2 and key == 0xd7ce59d8:
        # stage_batch_alpha restores the source opaque tunnel strips on this layout.
        bank = (path.parent/'source_data_ptr_kogane_tunnel_materials.jsd').read_bytes()
        if (len(bank) != 116 or struct.unpack_from('<4s4I', bank) !=
                (b'JGSD', 2, 1, 116, 0xaccf5eb5) or
                struct.unpack_from('<4I', bank, 40) != (4045019070, 64, 52, 16)):
            raise ValueError('unexpected Kogane tunnel material table')
        explicit_opaque = set(struct.unpack_from('<26H', bank, 64))
    batches, vertices = expand_world_vertices(raw, objects, batches, vertices)
    records, chunks = [], []
    counts = dict(opaque_city_triangles=0, alpha_triangles_excluded=0, sky_triangles_excluded=0,
                  degenerate_opaque_triangles=0, nonwall_opaque_triangles=0)
    for oi, obj in enumerate(objects):
        for bi in range(obj[4], obj[4]+obj[5]):
            vo, io, _, ni, tex, flags = batches[bi]
            if oi in sky_objects or obj[6] & 1:
                counts['sky_triangles_excluded'] += ni//3
                continue
            if flags & 1 and not (bi in explicit_opaque and tex == 59):
                counts['alpha_triangles_excluded'] += ni//3
                continue
            tri = vertices[vo+indices[io:io+ni].reshape(-1, 3)]
            n = np.cross(tri[:, 1]-tri[:, 0], tri[:, 2]-tri[:, 0])
            length = np.linalg.norm(n, axis=1)
            match = (length > 1e-8) & (np.abs(n[:, 1]) <= wall_y*length)
            counts['opaque_city_triangles'] += len(tri)
            counts['degenerate_opaque_triangles'] += int((length <= 1e-8).sum())
            counts['nonwall_opaque_triangles'] += int(((length > 1e-8) & ~match).sum())
            local = np.flatnonzero(match)
            if len(local):
                chunks.append(tri[local])
                records.extend((oi, bi, int(k), tex, flags, obj[6], obj[7]) for k in local)
    triangles = np.concatenate(chunks) if chunks else np.empty((0, 3, 3))
    return triangles, records, pvs, owners, counts, stage


def clip(poly, distance):
    if not poly:
        return poly
    result = []
    a = poly[-1]
    da = distance(a)
    for b in poly:
        db = distance(b)
        if (da < 0) != (db < 0):
            t = da / (da-db)
            result.append(tuple(x + (y-x)*t for x, y in zip(a, b)))
        if db >= 0:
            result.append(b)
        a, da = b, db
    return result


def overlap(wall, normal, shadow, margin):
    # Drop the dominant axis after projecting the shadow orthogonally onto
    # the wall. Keep the original signed separation as an affine attribute.
    k = int(np.argmax(np.abs(normal)))
    u, v = (k+1)%3, (k+2)%3
    delta = shadow - wall[0]
    gap = delta @ normal
    xy = delta - gap[:, None]*normal
    poly = list(zip(xy[:, u], xy[:, v], gap))
    w = (wall-wall[0])[:, [u, v]]
    sign = math.copysign(1., normal[k])
    for a, b in zip(w, (w[1], w[2], w[0])):
        dx, dy = b-a
        poly = clip(poly, lambda p: sign*(dx*(p[1]-a[1])-dy*(p[0]-a[0])))
    poly = clip(poly, lambda p: margin-p[2])
    poly = clip(poly, lambda p: margin+p[2])
    if len(poly) < 3:
        return None
    twice_area = sum(a[0]*b[1] - b[0]*a[1] for a,b in zip(poly, poly[1:]+poly[:1]))
    area = abs(twice_area*.5/normal[k])
    if area < .05:
        return None
    # A convex combination gives an interior point on the overlap.
    x = sum(p[0] for p in poly)/len(poly)
    y = sum(p[1] for p in poly)/len(poly)
    point = wall[0].copy()
    point[u] += x
    point[v] += y
    point[k] -= (normal[u]*x+normal[v]*y)/normal[k]
    return area, min(p[2] for p in poly), max(p[2] for p in poly), point


def shadow_models(data):
    magic, stage, sectors, models, count, om, op, length = struct.unpack_from('<4s7I', data)
    if magic != b'JSH1' or length != len(data):
        raise ValueError('Invalid static shadow bank')
    for i in range(count):
        sector, model, _, *matrix = struct.unpack_from('<HHI12f', data, op+i*56)
        vo, nv, io, ni, *_ = struct.unpack_from('<4I4f', data, om+32*model)
        v = np.frombuffer(data, '<f4', nv*3, vo).reshape(nv, 3).astype(float)
        t = np.frombuffer(data, '<u2', ni, io).reshape(-1, 3)
        m = np.asarray(matrix).reshape(3, 4)
        yield i, sector, model, (v @ m[:, :3].T + m[:, 3])[t]


def eligible_sectors(pvs, placement_sector, wall_sector, wall_kind):
    """Possible ordinary PVS rows before frustum, distance and event checks."""
    visible = []
    for seed, mask in enumerate(pvs):
        if not ((mask >> placement_sector) & 1):
            continue
        # The Shibuya special draw uses row 3, while the gated background
        # uses rows 29..50. Kinds 6..8 bypass the wall owner's own sector.
        if wall_kind == 7 and seed != 3:
            continue
        if wall_kind == 6 and not 29 <= seed < 51:
            continue
        if wall_sector is None or wall_kind in (6, 7, 8) or (mask >> wall_sector) & 1:
            visible.append(seed)
    return visible


def scan(assets, stage, shadow_path, margin, cosine, wall_y):
    shadow = shadow_path.read_bytes()
    magic, bank_stage, sectors, models, placements, _, _, size = struct.unpack_from('<4s7I', shadow)
    if magic != b'JSH1' or bank_stage != stage or size != len(shadow):
        raise ValueError(f'{shadow_path} is not the requested bank')
    report = dict(stage=stage, shadow_sha256=hashlib.sha256(shadow).hexdigest(),
                  parameters=dict(max_abs_normal_y=wall_y,min_parallel_cosine=cosine,
                                  max_normal_gap=margin,min_pair_area=.05),
                  sectors=sectors,shadow_models=models,shadow_placements=placements,
                  shadow_triangles=0,groups=[])
    if not placements:
        return report
    stage_path = assets/f'stage{stage}.jgs'
    triangles, ids, pvs, owners, counts, source_stage = city_mesh(stage_path, wall_y)
    if source_stage != stage or len(pvs) != sectors:
        raise ValueError('Incompatible ownership or shadow bank')
    n = np.cross(triangles[:, 1]-triangles[:, 0], triangles[:, 2]-triangles[:, 0])
    n /= np.linalg.norm(n, axis=1)[:, None]
    mins = triangles.min(1)
    maxs = triangles.max(1)
    groups = {}
    for placement, sector, model, tris in shadow_models(shadow):
        report['shadow_triangles'] += len(tris)
        possible = np.flatnonzero(((mins<=tris.max((0, 1))+margin) & (maxs>=tris.min((0, 1))-margin)).all(1))
        nearmin, nearmax, near_n = mins[possible], maxs[possible], n[possible]
        for face, t in enumerate(tris):
            norm = np.cross(t[1]-t[0], t[2]-t[0])
            length = np.linalg.norm(norm)
            if length < 1e-8:
                continue
            norm /= length
            selected = ((nearmin<=t.max(0)+margin)&(nearmax>=t.min(0)-margin)).all(1)
            selected &= np.abs(np.einsum('ij,j->i', near_n, norm)) >= cosine
            for i in possible[selected]:
                test = overlap(triangles[i], n[i], t, margin)
                if not test:
                    continue
                area, lo, hi, point = test
                oi, bi, local, tex, flags, oflags, owner = ids[i]
                ws, kind, lod2 = owners[owner] if owner else (None, None, 0.)
                key = (oi, bi, placement)
                if key not in groups:
                    cams = eligible_sectors(pvs, sector, ws, kind)
                    # Keep the empty case for unrestricted (no current sector) and
                    # transitional draws. Normal camera-sector tests can skip it.
                    groups[key] = dict(object=oi,batch=bi,tex=tex,far=bool(oflags&2),
                        twosided=bool(flags&2),wall_sector=ws,wall_kind=kind,wall_owner=owner,
                        lod_distance=round(math.sqrt(lod2),3),placement=placement,sector=sector,
                        model=model,orientation='wall',camera_sectors=cams,area=0.,pairs=0,
                        gap=[margin,-margin],exact_area=0.,near_area=0.,reps=[])
                g = groups[key]
                g['pairs'] += 1
                g['area'] += area
                g['exact_area'] += area if max(abs(lo),abs(hi))<=.01 else 0.
                g['near_area'] += area if max(abs(lo),abs(hi))<=1.5 else 0.
                g['gap'] = [min(lo,g['gap'][0]), max(hi,g['gap'][1])]
                rep = dict(city_face=local,shadow_face=face,point=point.round(5).tolist(),
                           normal=n[i].round(7).tolist(),area=round(area,4),
                           gap=[round(lo,5),round(hi,5)])
                if len(g['reps']) < 8 or area>g['reps'][-1]['area']:
                    g['reps'].append(rep)
                    g['reps'].sort(key=lambda r:-r['area'])
                    del g['reps'][8:]
    for g in groups.values():
        for key in ('area','near_area','exact_area'):
            g[key] = round(g[key],3)
        g['gap'] = [round(v,5) for v in g['gap']]
    report.update(**counts, wall_triangles=len(triangles),
                  city_sha256=hashlib.sha256(stage_path.read_bytes()).hexdigest(),
                  groups=sorted(groups.values(),key=lambda g:-g['area']))
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path, help='prepared portable asset directory')
    parser.add_argument('out', type=Path, help='directory for stageN.json reports')
    parser.add_argument('--stage', type=int, choices=range(1, 7), action='append',
                        help='scan this stage; repeat to select several (default: all six)')
    parser.add_argument('--shadow-file', action='append', default=[], metavar='STAGE=PATH',
                        help='replace a stage shadow input, e.g. with the actual loader dump')
    parser.add_argument('--gap', type=float, default=3., help='maximum normal separation in world units')
    parser.add_argument('--cosine', type=float, default=.998, help='minimum absolute dot of unit face normals')
    parser.add_argument('--wall-y', type=float, default=.25, help='maximum absolute Y of the wall unit normal')
    args = parser.parse_args()
    if not math.isfinite(args.gap) or not 0 < args.gap or not 0 < args.cosine <= 1 or not 0 <= args.wall_y <= 1:
        parser.error('invalid search tolerance')
    overrides = {}
    for entry in args.shadow_file:
        stage, separator, path = entry.partition('=')
        if not separator or stage not in '1 2 3 4 5 6'.split() or not path:
            parser.error('expected --shadow-file STAGE=PATH with a stage number from 1 to 6')
        overrides[int(stage)] = Path(path)
    args.out.mkdir(parents=True, exist_ok=True)
    for stage in args.stage or range(1, 7):
        path = overrides.get(stage, args.assets / f'shadows{stage}.bin')
        result = scan(args.assets, stage, path, args.gap, args.cosine, args.wall_y)
        target = args.out / f'stage{stage}.json'
        target.write_text(json.dumps(result, indent=1) + '\n')
        print(f'{target} {result["shadow_placements"]} placements, '
              f'{len(result["groups"])} wall/batch/placement groups', flush=True)


if __name__ == '__main__':
    main()
