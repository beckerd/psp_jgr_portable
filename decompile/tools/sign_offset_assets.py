#!/usr/bin/env python3
"""Audit Shibuya sign panels and emit only bank-bound geometry indices.

Atlas regions identify signs; they do not authorize a whole material to move.
Require an independent planar quad in front of same-facing opaque backing,
or the reviewed pole-mounted traffic signs' opposing rear surfaces.
Near/far aliases must be exact and belong to the same source owner. Geometry,
UVs, colors and textures are never exported or modified by this tool.
"""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import struct

import numpy as np

from pink_sign_depth_assets import area, subtract, fingerprint
from stage_visibility_assets import load, movable_objects

OFFSET = .25
# Reviewed sign regions, including the alternate LOD atlases. These are
# candidate filters only; every panel still needs the geometry proofs below.
REGIONS = [
    (6, (.86, .0, 1.005, 1.005), "TAKAHO BANK"),
    (7, (.768, .0, 1.005, 1.005), "pink lettering"),
    (9, (.63, .09, 1.005, .245), "gair"),
    (9, (.64, .0, .99, .085), "white sign above gair"),
    (36, (.10, .14, .28, .32), "green storefront sign"),
    (138, (.69, .0, 1.005, .21), "ICHIBAN TOP"),
    (147, (.66, .0, 1.005, .67), "storefront poster"),
    (155, (.64, .22, .84, .35), "Kengo Mary blue panel"),
    (155, (.0, .22, .64, .35), "Kengo Mary lettering"),
    (179, (.0, .0, .25, .245), "no-entry traffic sign"),
    (179, (.245, .0, .50, .245), "blue right-turn traffic sign"),
    (179, (.50, .0, .745, .24), "speed-limit traffic sign"),
    (179, (.75, .0, .985, .23), "yellow caution traffic sign"),
    (179, (.01, .23, .24, .455), "blue parking traffic sign"),
    (179, (.26, .23, .485, .455), "blue square traffic sign"),
    (179, (.505, .27, .735, .415), "blue left-arrow traffic sign"),
    (179, (.745, .22, .995, .47), "blue pedestrian traffic sign"),
    (179, (.0, .445, .255, .695), "no-U-turn traffic sign"),
    (179, (.49, .63, .75, .73), "blue street-name traffic sign A"),
    (179, (.49, .73, .75, .835), "blue street-name traffic sign B"),
    (179, (.745, .73, 1.005, .835), "blue street-name traffic sign C"),
    (206, (.0, .0, .25, 1.005), "TRC Records"),
    (207, (.87, .11, 1.005, 1.005), "yellow 2000 sign"),
    (209, (.0, .44, .60, .54), "PANIC lower lettering"),
    (209, (.22, .02, .70, .12), "PANIC upper lettering"),
    (210, (.74, .0, 1.005, .21), "orange shop sign"),
    (213, (.0, .38, .52, .58), "orange food-shop sign"),
    (238, (.0, .49, .50, .64), "safety sign"),
    (241, (.25, .50, .51, .67), "white shop lettering"),
    (242, (.18, .26, .61, 1.005), "orange restaurant menu"),
    (242, (.0, .26, .182, 1.005), "yellow restaurant menu"),
]


def coverage(triangle, support, gap_min=.002, gap_max=.25):
    """Union coverage by close, same-facing surfaces, with positive depth."""
    n = np.cross(triangle[1] - triangle[0], triangle[2] - triangle[0])
    length = np.linalg.norm(n)
    if length < 1e-6:
        return 0., [], []
    n /= length
    axes = [i for i in range(3) if i != int(np.argmax(abs(n)))]
    polygon = triangle[:, axes]
    if area(polygon) < 1e-6:
        return 0., [], []
    pieces, used, gaps = [polygon], [], []
    for si, s in enumerate(support):
        sn = np.cross(s[1] - s[0], s[2] - s[0])
        length = np.linalg.norm(sn)
        if length < 1e-6:
            continue
        sn /= length
        gap = (triangle - s[0]) @ sn
        if n @ sn < .9999 or gap.min() < gap_min or gap.max() > gap_max:
            continue
        nextpieces = [part for p in pieces for part in subtract(p, s[:, axes])]
        removed = sum(area(p) for p in pieces) - sum(area(p) for p in nextpieces)
        if removed > max(1e-6, area(polygon) * 1e-6):
            used.append(si)
            gaps.extend([float(gap.min()), float(gap.max())])
        pieces = nextpieces
        if not pieces:
            break
    return 1 - sum(area(p) for p in pieces) / area(polygon), used, gaps


def sphere(points):
    low, high = points.min(0), points.max(0)
    center = (low + high) * .5
    radius = np.linalg.norm(high - low) * .5
    radius += .05 + (abs(center).sum() + radius) * 1e-5
    return center, radius


def calibrate(bank):
    data, objects, batches, vertices, indices = load(bank)
    excluded = movable_objects(bank, data, objects, batches)
    uvcolor = np.frombuffer(data, dtype=np.dtype([
        ("uv", "<f4", 2), ("color", "<u4"), ("position", "<f4", 3)]),
        count=len(vertices), offset=struct.unpack_from("<I", data, 36)[0])
    visibility = bank.with_suffix(".jvo").read_bytes()
    key = fingerprint(data, batches)
    magic, no, nc, vk, _, _, nx, nz, ng = struct.unpack_from("<4sIIIiiIII", visibility)
    if magic != b"JVO5" or no != len(objects) or vk != key:
        raise ValueError("Visibility bank does not match complete geometry")
    boxes = np.frombuffer(visibility, "<f4", no * 6, 36).reshape(-1, 6)
    occluders = []
    for i in range(nc):
        off = 36 + no * 24 + i * 80
        owner, count = struct.unpack_from("<2H", visibility, off + 76)
        occluders.append((owner, count >> 3,
                          np.array(struct.unpack_from("<12f", visibility, off)).reshape(4, 3)[:count & 7]))
    go = 36 + no * 24 + nc * 80 + nx * nz * 128
    group_for = {}
    for i in range(ng):
        x, y, z, radius, first, count = struct.unpack_from("<4f2H", visibility, go + i * 20)
        members = struct.unpack_from("<" + "H" * count, visibility, go + ng * 20 + first * 2)
        for oi in members:
            group_for[oi] = (np.array([x, y, z]), radius)

    owner_groups = collections.defaultdict(list)
    for oi, obj in enumerate(objects):
        if oi not in excluded and not obj[6] & 5:
            owner_groups[obj[7], obj[6]].append(oi)
    batch_owner = {bi: oi for oi, obj in enumerate(objects)
                   for bi in range(obj[4], obj[4] + obj[5])}
    panels, rejected = [], []
    for members in owner_groups.values():
        support, support_ids = [], []
        traffic_support, traffic_support_ids = [], []
        for oi in members:
            obj = objects[oi]
            for bi in range(obj[4], obj[4] + obj[5]):
                vo, io, nv, ni, tex, flags = batches[bi]
                traffic = tex == 179 and flags == 1
                if flags and not traffic:
                    continue
                ix = indices[io:io + ni].reshape(-1, 3) + vo
                opaque = np.all(uvcolor["color"][ix] >> 24 == 255, axis=1)
                if traffic:
                    traffic_support.extend(vertices[ix[opaque]])
                    traffic_support_ids.extend(ix[opaque])
                else:
                    support.extend(vertices[ix[opaque]])
                    support_ids.extend(ix[opaque])
        if not support and not traffic_support:
            continue
        support = np.array(support)
        traffic_support = np.array(traffic_support)
        for oi in members:
            obj = objects[oi]
            for bi in range(obj[4], obj[4] + obj[5]):
                vo, io, nv, ni, tex, flags = batches[bi]
                regions = [r for r in REGIONS if r[0] == tex]
                traffic = tex == 179 and flags == 1
                if (flags and not traffic) or (tex == 179 and not traffic) or not regions:
                    continue
                ix = indices[io:io + ni].reshape(-1, 3)
                ts = vertices[vo + ix]
                normals = np.cross(ts[:, 1] - ts[:, 0], ts[:, 2] - ts[:, 0])
                normals /= np.maximum(np.linalg.norm(normals, axis=1)[:, None], 1e-20)
                visited = set()
                for ti, tri in enumerate(ts):
                    if ti in visited or abs(normals[ti, 1]) > .5:
                        continue
                    coords = uvcolor["uv"][vo + ix[ti]]
                    names = [name for _, (u0, v0, u1, v1), name in regions
                             if np.all(coords.min(0) >= [u0, v0]) and
                             np.all(coords.max(0) <= [u1, v1])]
                    if not names:
                        continue
                    # A complete connected panel, not an isolated triangle.
                    chosen, used = {ti}, set(map(int, ix[ti]))
                    while True:
                        added = [j for j in range(len(ts)) if j not in chosen and
                                 used.intersection(ix[j]) and normals[j] @ normals[ti] > .9999 and
                                 np.max(abs((ts[j] - tri[0]) @ normals[ti])) < .003]
                        if not added:
                            break
                        chosen.update(added)
                        for j in added:
                            used.update(map(int, ix[j]))
                    visited.update(chosen)
                    chosen, used = sorted(chosen), sorted(used)
                    row = dict(name=names[0], object=oi, batch=bi, texture=tex, lod=obj[6],
                               triangles=chosen, vertices=used)
                    reasons = []
                    if len(chosen) != 2 or chosen[1] != chosen[0] + 1 or len(used) != 4 or used[-1] - used[0] != 3:
                        reasons.append("not an independent indexed quad")
                    if set(used).intersection(np.delete(ix, chosen, axis=0).ravel()):
                        reasons.append("vertices shared with other faces")
                    if not np.all(uvcolor["color"][vo + np.array(used)] >> 24 == 255):
                        reasons.append("nonopaque vertices")
                    # This atlas mixes cutout traffic signs. Only the
                    # reviewed front UV regions are selected; their grey
                    # reverses lie ~0.017 units behind, facing away.
                    # Reverse the support winding for the same plane-gap
                    # calculation. This proves geometry coverage, not an
                    # opaque occluder or a change to the alpha material.
                    backing = traffic_support[:, ::-1] if traffic else support
                    backing_ids = traffic_support_ids if traffic else support_ids
                    proofs = [coverage(ts[j], backing, .005, .03) if traffic else
                              coverage(ts[j], backing) for j in chosen]
                    row["coverage_min"] = min(p[0] for p in proofs)
                    gaps = [g for p in proofs for g in p[2]]
                    row["gap"] = [min(gaps), max(gaps)] if gaps else None
                    row["backing_vertices"] = sorted(set(int(v) for p in proofs for si in p[1]
                                                        for v in backing_ids[si]))
                    if traffic:
                        row["backing_kind"] = "opposing grey rear"
                        row["separation_after"] = [g + OFFSET for g in row["gap"]] if gaps else None
                    row["coverage_mode"] = "front within backing"
                    coverage_ok = row["coverage_min"] >= .995
                    if traffic and names[0] == "yellow caution traffic sign":
                        # The yellow artwork is a cutout diamond on a square
                        # front quad; its rear is an actual diamond. Prove
                        # the whole close rear lies inside the front, rather
                        # than requiring backing beneath transparent corners.
                        rear_used = sorted({si for p in proofs for si in p[1]})
                        rear_coverage = [coverage(backing[si], ts[chosen], -.03, -.005)[0]
                                         for si in rear_used]
                        row["rear_coverage_min"] = min(rear_coverage, default=0.)
                        row["coverage_mode"] = "diamond rear within cutout front"
                        coverage_ok = (len(rear_used) == 2 and len(row["backing_vertices"]) == 4 and
                                       .48 <= row["coverage_min"] <= .50 and
                                       row["rear_coverage_min"] >= .995)
                    # PANIC's upper edge overhangs its backing by <0.14% of
                    # one triangle's area. Translate the whole independent
                    # quad; never split geometry to force complete coverage.
                    if not coverage_ok:
                        reasons.append("insufficient close opposing rear" if traffic else
                                       "insufficient close same-facing backing")
                    ahead_support = np.concatenate((traffic_support, backing)) if traffic else support
                    ahead = max(coverage(ts[j], ahead_support, -.251, -.002)[0] for j in chosen)
                    row["ahead_coverage"] = ahead
                    if ahead > .001:
                        reasons.append("another parallel face lies in the offset path")
                    aliases = []
                    for bj, other in enumerate(batches):
                        if bj == bi:
                            continue
                        ov, ox, onv, oni, ot, of = other
                        if ov < vo + nv and ov + onv > vo and set(np.array(used) + vo).intersection(indices[ox:ox + oni] + ov):
                            owner = batch_owner[bj]
                            if (other != batches[bi] or objects[owner][7] != obj[7] or
                                    (objects[owner][6] ^ obj[6]) != 2):
                                reasons.append("vertices shared outside exact near/far alias")
                            else:
                                aliases.append(bj)
                    row["alias_batches"] = aliases
                    # Match resident float vertex writes, then verify every
                    # sphere. Only the two existing box extents may expand.
                    p = vertices[vo + np.array(used)].astype(np.float32)
                    t = ts[chosen[0]].astype(np.float32)
                    normal = np.cross(t[1] - t[0], t[2] - t[0])
                    normal /= np.linalg.norm(normal)
                    moved = (p + normal * np.float32(OFFSET)).astype(float)
                    c, radius = sphere(vertices[vo:vo + nv])
                    checks = dict(object_sphere=np.all(np.linalg.norm(moved - np.array(obj[:3]), axis=1) <= obj[3]),
                                  batch_sphere=np.all(np.linalg.norm(moved - c, axis=1) <= radius),
                                  visibility_group=np.all(np.linalg.norm(moved - group_for[oi][0], axis=1) <= group_for[oi][1]))
                    checks["clip_spheres"] = True
                    for step in (96, 192):
                        for start in sorted({j * 3 // step * step for j in chosen}):
                            c, radius = sphere(vertices[vo + ix.ravel()[start:start + step]])
                            local = sorted(set(used).intersection(ix.ravel()[start:start + step]))
                            shifted = vertices[vo + np.array(local)].astype(np.float32) + normal * np.float32(OFFSET)
                            if not np.all(np.linalg.norm(shifted - c, axis=1) <= radius):
                                checks["clip_spheres"] = False
                    row["sphere_bounds_preserved"] = {k: bool(v) for k, v in checks.items()}
                    reasons.extend(k + " exceeded" for k, good in checks.items() if not good)
                    row["expand_visibility_box"] = bool(np.any(abs(moved - boxes[oi, :3]) > boxes[oi, 3:]))
                    row["expand_batch_box"] = bool(np.any(moved < vertices[vo:vo + nv].min(0)) or
                                                  np.any(moved > vertices[vo:vo + nv].max(0)))
                    # Occluders have a 2-unit inset. Verify no occluder is on
                    # the translated sign plane: their proof then remains
                    # supported by untouched geometry.
                    for owner, alias, poly in occluders:
                        if oi not in (owner, alias - 1):
                            continue
                        if np.max(abs((poly - tri[0]) @ normals[ti])) < .004:
                            axes = [k for k in range(3) if k != int(np.argmax(abs(normals[ti])))]
                            if np.all(poly[:, axes].max(0) >= ts[chosen][:, :, axes].reshape(-1, 2).min(0)) and np.all(poly[:, axes].min(0) <= ts[chosen][:, :, axes].reshape(-1, 2).max(0)):
                                reasons.append("translated panel may support retained occluder")
                    if reasons:
                        row["reasons"] = sorted(set(reasons))
                        rejected.append(row)
                    else:
                        panels.append(row)
    panels.sort(key=lambda r: (r["batch"], r["triangles"][0]))
    records = []
    for i, row in enumerate(panels):
        alias = 0
        for j, other in enumerate(panels[:i]):
            if other["batch"] in row["alias_batches"] and other["vertices"] == row["vertices"]:
                alias = j + 1
                break
        records.append([row["object"], row["batch"], row["triangles"][0] * 3,
                        row["vertices"][0], 4, alias])
    # Every shared storage alias is represented, so paged and shared layouts
    # receive the same correction and never move an unaudited face.
    for row in panels:
        for alias in row["alias_batches"]:
            if not any(other["batch"] == alias and other["vertices"] == row["vertices"] for other in panels):
                raise ValueError("An accepted panel has an unaudited storage alias")
    touched = {batches[r["batch"]][0] + v for r in panels for v in r["vertices"]}
    for row in panels:
        if touched.intersection(row["backing_vertices"]):
            raise ValueError("A selected panel's backing would also move")
    return dict(key=key, bank_sha256=hashlib.sha256(data).hexdigest(), offset=OFFSET,
                reviewed_static_objects=sum(map(len, owner_groups.values())),
                excluded_movable_objects=len(excluded), records=records,
                panels=panels, rejected=rejected,
                families=dict(collections.Counter(r["name"] for r in panels)))


def emit(report):
    text = "/* Generated by sign_offset_assets.py: compatibility key and geometry indices only. */\n"
    text += f"#define stage_sign_key 0x{report['key']:08x}u\n"
    text += "static const StageSignOffset stage_sign_offsets[]={\n"
    text += "".join("    {" + ",".join(map(str, row)) + "},\n" for row in report["records"])
    return text + "};\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bank", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    report = calibrate(args.bank)
    args.out.write_text(emit(report))
    args.report.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(dict(panels=len(report["panels"]), rejected=len(report["rejected"]),
                          families=report["families"]), indent=2))


if __name__ == "__main__":
    main()
