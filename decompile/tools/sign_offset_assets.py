#!/usr/bin/env python3
"""Certify signs and Benten facade details and emit bank-bound indices.

Atlas regions identify signs; they do not authorize a whole material to move.
Require an independent planar artwork quad with close supporting geometry.
Preserve all material flags; expand existing bounds once at load time.
In Benten, survey every static textured facade, including windows and doors;
the old sign-atlas shortlist missed their almost coplanar wall overlays.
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


# Additional regions visually reviewed in each prepared city atlas. These
# are front-artwork filters; the bank-bound geometry proof remains mandatory.
EXTRA_REGIONS = {
    1: [
        (183, (0.336, 0.454, 0.758, 0.593), 'red restaurant panel', 0.97),
        (209, (0.226, 0.023, 0.699, 0.115), 'PANIC upper lettering', 0.97),
        (224, (-0.001, 0.807, 0.503, 1.001), 'blue storefront placard', 0.97),
        (154, (0.003, 0.615, 0.421, 0.695), 'Double Bird panel', 0.97),
        (57, (0.34, -0.001, 0.499, 0.817), 'pedestrian button instructions', 0.97),
        (57, (0.332, -0.001, 0.499, 0.809), 'pedestrian button instructions', 0.97),
        (57, (-0.001, -0.001, 0.342, 0.817), 'Shibuya station-name panel', 0.97),
        (111, (0.003, 0.772, 0.774, 0.997), 'blue direction board strip', 0.97),
        (111, (-0.001, -0.001, 1.001, 0.77), 'blue direction board', 0.97),
        (30, (-0.001, 0.615, 1.005, 1.001), 'striped warning board', 0.97),
        (188, (-0.001, 0.223, 1.005, 0.389), 'SALE panel', 0.97),
        (81, (0.003, 0.313, 0.632, 0.605), 'white roadside information board', 0.97),
        (224, (-0.001, 0.497, 0.503, 0.809), 'yellow storefront placard', 0.97),
    ],
    2: [
        (200, (0.285, 0.505, 0.523, 0.75), 'factory emblem', 0.97),
        (200, (0.266, 0.211, 0.33, 0.276), 'factory lettering', 0.97),
        (200, (0.266, 0.085, 0.33, 0.15), 'factory lettering', 0.97),
        (200, (0.266, 0.148, 0.33, 0.213), 'factory lettering', 0.97),
        (200, (0.266, 0.274, 0.33, 0.338), 'factory lettering', 0.97),
        (200, (0.266, 0.336, 0.33, 0.401), 'factory lettering', 0.97),
        (200, (0.266, -0.001, 0.444, 0.083), 'factory lettering', 0.97),
        (200, (0.666, 0.348, 0.738, 0.421), 'factory lettering', 0.97),
        (200, (0.666, 0.277, 0.738, 0.35), 'factory lettering', 0.97),
        (200, (0.666, 0.203, 0.738, 0.276), 'factory lettering', 0.97),
        (200, (0.666, 0.423, 0.738, 0.495), 'factory lettering', 0.97),
        (196, (0.328, 0.007, 0.66, 0.334), 'factory lettering', 0.97),
        (196, (0.658, 0.007, 0.989, 0.334), 'factory lettering', 0.97),
        (196, (-0.001, 0.336, 0.33, 0.664), 'factory lettering', 0.97),
        (196, (0.658, 0.666, 0.989, 0.993), 'factory lettering', 0.97),
        (196, (0.328, 0.336, 0.66, 0.664), 'factory lettering', 0.97),
        (196, (0.658, 0.336, 0.989, 0.664), 'factory lettering', 0.97),
        (196, (-0.001, 0.666, 0.33, 0.993), 'factory lettering', 0.97),
        (196, (0.328, 0.666, 0.66, 0.993), 'factory lettering', 0.97),
        (196, (-0.001, 0.007, 0.33, 0.334), 'factory lettering', 0.97),
        (124, (0.175, 0.842, 0.448, 1.001), 'blue wall poster', 0.97),
        (125, (0.572, 0.685, 0.993, 0.813), 'business nameplate', 0.97),
        (103, (0.752, 0.203, 0.879, 0.326), 'shop lettering', 0.97),
        (103, (0.626, 0.203, 0.754, 0.326), 'shop lettering', 0.97),
        (103, (0.501, 0.203, 0.628, 0.326), 'shop lettering', 0.97),
        (103, (0.501, 0.45, 0.628, 0.577), 'shop lettering', 0.97),
        (103, (0.752, 0.328, 0.879, 0.452), 'shop lettering', 0.97),
        (103, (0.626, 0.328, 0.754, 0.452), 'shop lettering', 0.97),
        (103, (0.501, 0.328, 0.628, 0.452), 'shop lettering', 0.97),
        (111, (-0.001, 0.124, 0.079, 0.413), 'yellow shop nameplate', 0.97),
        (110, (0.928, 0.721, 1.005, 1.001), 'yellow shop nameplate', 0.97),
        (129, (0.685, 0.003, 1.005, 0.354), 'delivery van sign', 0.97),
        (40, (0.752, 0.666, 1.005, 1.001), 'election poster', 0.97),
        (40, (0.752, 0.332, 1.005, 0.668), 'election poster', 0.97),
        (40, (0.752, -0.001, 1.005, 0.334), 'election poster', 0.97),
    ],
    3: [
        (149, (-0.001, 0.364, 0.389, 0.495), 'yellow shop nameplate', 0.97),
        (149, (0.83, 0.203, 1.005, 0.307), 'dark shop nameplate', 0.97),
        (149, (0.83, 0.426, 1.005, 1.001), 'white vertical shop sign', 0.97),
        (16, (0.16, 0.697, 0.711, 1.001), 'white wall notice', 0.97),
        (16, (0.717, 0.383, 1.001, 1.001), 'red vertical shop sign', 0.97),
        (16, (0.16, 0.391, 0.711, 0.691), 'shop advertisements', 0.97),
        (17, (-0.001, -0.001, 0.664, 0.495), 'karaoke and arcade sign', 0.97),
        (17, (0.407, 0.505, 0.997, 0.993), 'Yellow club sign', 0.97),
        (48, (-0.001, 0.501, 0.503, 1.001), 'clinic shutter lettering', 0.97),
        (98, (0.674, -0.001, 1.001, 0.166), 'clinic storefront sign', 0.97),
        (98, (0.913, 0.168, 1.001, 0.491), 'blue clinic nameplate', 0.97),
        (98, (0.677, 0.666, 0.872, 0.86), 'property poster', 0.97),
        (99, (0.838, 0.45, 0.926, 0.632), 'green vertical shop sign', 0.97),
        (103, (-0.001, -0.001, 0.499, 0.26), 'Cafe Chiku sign', 0.97),
        (228, (0.552, 0.011, 0.687, 0.146), 'blue overhead pictogram', 0.97),
        (228, (0.423, 0.011, 0.554, 0.146), 'blue overhead pictogram', 0.97),
        (228, (0.289, 0.011, 0.425, 0.146), 'blue overhead pictogram', 0.97),
        (228, (0.423, 0.011, 0.817, 0.146), 'blue overhead pictogram', 0.97),
        (228, (0.685, 0.011, 0.817, 0.146), 'blue overhead pictogram', 0.97),
        (98, (0.874, 0.674, 1.001, 0.856), 'small wall poster', 0.97),
        (100, (0.387, 0.077, 0.495, 0.142), 'yellow wall advertisement', 0.97),
        (100, (0.846, 0.172, 0.954, 0.232), 'orange wall advertisement', 0.97),
        (103, (0.493, 0.317, 1.005, 1.001), 'cafe menu', 0.97),
        (175, (0.752, -0.001, 0.848, 0.13), 'blue vertical shop sign', 0.97),
        (33, (0.195, -0.001, 0.393, 0.193), 'station entrance pictogram', 0.97),
        (33, (0.003, -0.001, 0.201, 0.193), 'station entrance pictogram', 0.97),
        (192, (0.199, 0.372, 0.413, 0.75), 'down-arrow traffic sign', 0.97),
        (192, (0.799, 0.199, 1.001, 1.001), 'one-way traffic sign', 0.97),
        (192, (0.407, 0.391, 0.805, 0.613), 'bicycle direction sign', 0.97),
        (192, (0.419, 0.619, 0.797, 0.997), 'pedestrian traffic sign', 0.97),
        (192, (0.003, -0.001, 0.381, 0.37), 'taxi stand sign', 0.97),
        (193, (-0.001, 0.497, 0.754, 1.001), 'blue road direction board', 0.97),
        (28, (-0.001, 0.109, 1.005, 0.911), 'wall notice board', 0.97),
        (30, (-0.001, 0.556, 0.444, 1.001), 'fire hydrant sign', 0.97),
        (176, (0.238, 0.152, 0.499, 0.295), 'theater nameplate', 0.97),
        (33, (0.423, 0.03, 0.495, 0.103), 'station direction arrow', 0.97),
        (238, (-0.001, 0.775, 1.005, 1.001), 'driving-school sign', 0.97),
        (252, (-0.001, -0.001, 0.636, 0.554), 'yellow exit directory', 0.97),
        (33, (0.838, 0.709, 0.907, 1.001), 'vertical exit directory', 0.97),
        (33, (0.391, -0.001, 0.907, 0.193), 'station platform directory', 0.97),
        (125, (-0.001, 0.485, 1.013, 0.628), 'METRO sign', 0.97),
        (33, (0.709, 0.426, 0.907, 0.719), 'no-smoking sign', 0.97),
        (33, (0.391, 0.493, 0.679, 0.621), 'exit arrow sign', 0.97),
        (33, (0.391, 0.489, 0.679, 0.621), 'exit arrow sign', 0.97),
        (33, (0.391, 0.493, 0.676, 0.621), 'exit arrow sign', 0.97),
        (33, (0.391, 0.489, 0.676, 0.621), 'exit arrow sign', 0.97),
        (168, (-0.001, 0.305, 0.523, 1.001), 'exit directory', 0.97),
        (168, (0.191, 0.344, 0.319, 0.472), 'exit pictogram', 0.97),
        (155, (0.023, 0.046, 0.385, 0.499), 'concert poster', 0.97),
        (174, (0.411, 0.054, 0.777, 0.53), 'concert poster', 0.97),
        (158, (0.011, -0.001, 0.668, 0.719), 'theater poster', 0.97),
        (161, (-0.001, -0.001, 0.809, 1.001), 'theater poster', 0.97),
        (125, (-0.001, 0.485, 1.013, 0.636), 'METRO sign', 0.97),
        (16, (0.156, 0.697, 0.715, 1.001), 'white wall notice', 0.97),
    ],
    5: [
        (105, (-0.001, -0.001, 1.005, 1.001), 'Grind City direction board', 0.97),
        (116, (0.356, 0.423, 0.593, 0.664), 'yellow traffic warning sign', 0.97),
        (116, (0.356, 0.662, 0.593, 1.005), 'no-parking sign', 0.97),
        (116, (-0.001, 0.207, 0.593, 0.428), 'one-way left sign', 0.97),
        (117, (-0.001, -0.001, 0.334, 0.334), 'no-parking restriction sign', 0.97),
        (117, (0.332, 0.662, 0.668, 1.001), 'restriction sign', 0.97),
        (116, (-0.001, -0.001, 0.593, 0.217), 'one-way right sign', 0.97),
        (117, (0.67, 0.328, 1.005, 0.668), 'no-bicycles sign', 0.97),
        (117, (-0.001, 0.662, 0.334, 1.001), 'traffic restriction sign', 0.97),
        (117, (0.67, 0.662, 1.005, 1.001), 'no-turns sign', 0.97),
        (117, (-0.001, 0.328, 0.334, 0.668), 'traffic restriction sign', 0.97),
        (117, (0.332, 0.328, 0.668, 0.668), 'no-U-turn sign', 0.97),
        (116, (0.591, -0.001, 1.001, 0.715), 'parking regulation sign', 0.97),
        (116, (0.595, 0.701, 1.005, 1.005), 'parking direction sign', 0.97),
        (116, (-0.001, 0.787, 0.358, 1.005), 'road closed sign', 0.97),
        (117, (0.67, -0.001, 1.005, 0.334), 'no-turn sign', 0.97),
    ],
    6: [
        (122, (0.356, 0.662, 0.593, 1.005), 'no-parking sign', 0.97),
        (122, (-0.001, -0.001, 0.593, 0.217), 'one-way sign', 0.97),
        (124, (0.332, 0.662, 0.668, 1.001), 'restriction sign', 0.97),
    ],
}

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
    # Whole-level surveys have many unrelated faces in a source model. This
    # broad phase only removes triangles outside the maximum plane gap;
    # the same winding, depth and polygon-union proof still follows.
    if not len(support):
        return 0., [], []
    support = np.asarray(support)
    pad = max(abs(gap_min), abs(gap_max)) + .001
    candidates = np.flatnonzero(
        np.all(support.max(1) >= triangle.min(0)-pad, axis=1) &
        np.all(support.min(1) <= triangle.max(0)+pad, axis=1))
    for si in candidates:
        s = support[si]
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
            used.append(int(si))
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
    stage = int(bank.stem.removeprefix("stage"))
    data, objects, batches, vertices, indices = load(bank)
    extra_regions = list(EXTRA_REGIONS[stage])
    window_distances = {}
    if stage == 3:
        from benten_surface_offsets import window_stack_distances
        window_distances = window_stack_distances(data, objects, batches, vertices, indices, coverage)
        # Reviewed across the whole Benten atlas: windows, door panels,
        # storefront lettering, posters and small facade trim all use the
        # same thin overlay construction. A material alone never authorizes
        # a move: require an independent quad, positive backing clearance,
        # no face in its offset path, stable layer ordering, valid LOD aliases,
        # preserved visibility groups and no retained occluder support.
        extra_regions.extend((tex, (-100., -100., 100., 100.),
                              f"Benten facade detail (atlas {tex})", .97)
                             for tex in range(struct.unpack_from("<I", data, 4)[0]))
    stage_regions = (REGIONS if stage == 1 else []) + [r[:3] for r in extra_regions]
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
        all_support, all_support_ids = [], []
        for oi in members:
            obj = objects[oi]
            for bi in range(obj[4], obj[4] + obj[5]):
                vo, io, nv, ni, tex, flags = batches[bi]
                traffic = stage == 1 and tex == 179 and flags == 1
                if flags & 20:
                    continue
                ix = indices[io:io + ni].reshape(-1, 3) + vo
                opaque = np.all(uvcolor["color"][ix] >> 24 == 255, axis=1)
                # Opaque-pass materials ignore vertex alpha because blending
                # and alpha testing are disabled. Cutouts still require
                # fully opaque vertices for this geometry-only proof.
                solid = opaque if flags & 1 else np.ones(len(ix), dtype=bool)
                all_support.extend(vertices[ix[solid]])
                all_support_ids.extend(ix[solid])
                if traffic:
                    traffic_support.extend(vertices[ix[opaque]])
                    traffic_support_ids.extend(ix[opaque])
                elif flags == 0:
                    support.extend(vertices[ix[opaque]])
                    support_ids.extend(ix[opaque])
        if not all_support:
            continue
        support = np.array(support)
        traffic_support = np.array(traffic_support)
        all_support = np.array(all_support)
        all_normals = np.cross(all_support[:, 1]-all_support[:, 0], all_support[:, 2]-all_support[:, 0])
        all_normals /= np.maximum(np.linalg.norm(all_normals, axis=1)[:, None], 1e-20)
        for oi in members:
            obj = objects[oi]
            for bi in range(obj[4], obj[4] + obj[5]):
                vo, io, nv, ni, tex, flags = batches[bi]
                regions = [r for r in stage_regions if r[0] == tex]
                traffic = stage == 1 and tex == 179 and flags == 1
                extra_texture = any(r[0] == tex for r in extra_regions)
                if (flags and not traffic and not extra_texture) or (stage == 1 and tex == 179 and not traffic) or not regions:
                    continue
                ix = indices[io:io + ni].reshape(-1, 3)
                ts = vertices[vo + ix]
                normals = np.cross(ts[:, 1] - ts[:, 0], ts[:, 2] - ts[:, 0])
                normals /= np.maximum(np.linalg.norm(normals, axis=1)[:, None], 1e-20)
                visited = set()
                for ti, tri in enumerate(ts):
                    if ti in visited or np.linalg.norm(normals[ti]) < .5 or abs(normals[ti, 1]) > .5:
                        continue
                    coords = uvcolor["uv"][vo + ix[ti]]
                    names = [name for _, (u0, v0, u1, v1), name in regions
                             if np.all(coords.min(0) >= [u0, v0]) and
                             np.all(coords.max(0) <= [u1, v1])]
                    if not names:
                        continue
                    extra = [r for r in extra_regions if r[0] == tex and r[2] == names[0]]
                    if flags & 20 or (flags and not traffic and not extra):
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
                               triangles=chosen, vertices=used, flags=flags)
                    stack = (oi, bi, chosen[0]) in window_distances
                    distance = window_distances.get((oi, bi, chosen[0]), OFFSET)
                    if stack:
                        row["distance"] = distance
                    reasons = []
                    if extra:
                        panel_uv = uvcolor["uv"][vo + np.array(used)]
                        if not any(np.all(panel_uv.min(0) >= r[1][:2]) and
                                   np.all(panel_uv.max(0) <= r[1][2:]) for r in extra):
                            reasons.append("whole quad extends outside reviewed artwork")
                    if len(chosen) != 2 or chosen[1] != chosen[0] + 1 or len(used) != 4 or used[-1] - used[0] != 3:
                        reasons.append("not an independent indexed quad")
                    if set(used).intersection(np.delete(ix, chosen, axis=0).ravel()):
                        reasons.append("vertices shared with other faces")
                    if (not extra or flags & 1) and not np.all(uvcolor["color"][vo + np.array(used)] >> 24 == 255):
                        reasons.append("nonopaque vertices")
                    # This atlas mixes cutout traffic signs. Only the
                    # reviewed front UV regions are selected; their grey
                    # reverses lie ~0.017 units behind, facing away.
                    # Reverse the support winding for the same plane-gap
                    # calculation. This proves geometry coverage, not an
                    # opaque occluder or a change to the alpha material.
                    backing = traffic_support[:, ::-1] if traffic else support
                    backing_ids = traffic_support_ids if traffic else support_ids
                    if extra:
                        backing = all_support.copy()
                        reverse = np.sum(all_normals*normals[ti], axis=1) < 0
                        backing[reverse] = backing[reverse, ::-1]
                        backing_ids = all_support_ids
                    proofs = [coverage(ts[j], backing, .005, .03) if traffic else
                              coverage(ts[j], backing, .002, .5) if stage == 3 else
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
                    row["coverage_required"] = min(r[3] for r in extra) if extra else .995
                    coverage_ok = row["coverage_min"] >= row["coverage_required"]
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
                    if extra:
                        ahead_support = np.concatenate((all_support, all_support[:, ::-1]))
                    ahead = max(coverage(ts[j], ahead_support, -.251, -.002)[0] for j in chosen)
                    row["ahead_coverage"] = ahead
                    if ahead > .001 and not stack:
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
                    moved = (p + normal * np.float32(distance)).astype(float)
                    c, radius = sphere(vertices[vo:vo + nv])
                    checks = dict(object_sphere=np.all(np.linalg.norm(moved - np.array(obj[:3]), axis=1) <= obj[3]),
                                  batch_sphere=np.all(np.linalg.norm(moved - c, axis=1) <= radius),
                                  visibility_group=np.all(np.linalg.norm(moved - group_for[oi][0], axis=1) <= group_for[oi][1]))
                    checks["clip_spheres"] = True
                    for step in (96, 192):
                        for start in sorted({j * 3 // step * step for j in chosen}):
                            c, radius = sphere(vertices[vo + ix.ravel()[start:start + step]])
                            local = sorted(set(used).intersection(ix.ravel()[start:start + step]))
                            shifted = vertices[vo + np.array(local)].astype(np.float32) + normal * np.float32(distance)
                            if not np.all(np.linalg.norm(shifted - c, axis=1) <= radius):
                                checks["clip_spheres"] = False
                    row["sphere_bounds_preserved"] = {k: bool(v) for k, v in checks.items()}
                    row["grow_bounds"] = [k for k, good in checks.items() if not good and k != "visibility_group"]
                    if not checks["visibility_group"]:
                        reasons.append("visibility_group exceeded")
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
    # Some authored far meshes omit the rear while retaining the exact
    # front artwork. Match all four original vertices (UV/color exact, positions within
    # 0.001 for source LOD conversion rounding),
    # winding, source owner and material to a certified near front. This
    # also covers separately stored far geometry, not just shared batches.
    near_panels = [p for p in panels if p["lod"] == 0]
    retained_rejections = []
    for row in rejected:
        if row["lod"] != 2 or row["reasons"] != ["insufficient close same-facing backing"]:
            retained_rejections.append(row)
            continue
        b = batches[row["batch"]]
        matched = None
        for near in near_panels:
            nb = batches[near["batch"]]
            if (objects[near["object"]][7] != objects[row["object"]][7] or
                    (near["texture"],near["flags"],near["name"]) != (row["texture"],row["flags"],row["name"])):
                continue
            far_vertices = uvcolor[b[0]+np.array(row["vertices"])]
            near_vertices = uvcolor[nb[0]+np.array(near["vertices"])]
            if (not np.array_equal(far_vertices["uv"],near_vertices["uv"]) or
                    not np.array_equal(far_vertices["color"],near_vertices["color"]) or
                    np.max(abs(far_vertices["position"]-near_vertices["position"])) > .001):
                continue
            ri = indices[b[1]+row["triangles"][0]*3:b[1]+row["triangles"][0]*3+6]-row["vertices"][0]
            ni = indices[nb[1]+near["triangles"][0]*3:nb[1]+near["triangles"][0]*3+6]-near["vertices"][0]
            if not np.array_equal(ri,ni):
                continue
            matched = near
            break
        if matched is None:
            retained_rejections.append(row)
            continue
        row.pop("reasons")
        row["lod_proof_from"] = [matched["batch"],matched["triangles"][0]]
        row["lod_position_error"] = float(np.max(abs(far_vertices["position"]-near_vertices["position"])))
        for field in ("coverage_min","coverage_required","coverage_mode","gap","backing_vertices"):
            row[field] = matched[field]
        panels.append(row)
    rejected = retained_rejections
    # A failing LOD invalidates its shared counterpart as well. Keep the
    # reason in the review report rather than emitting a partial pair.
    accepted = {(r["batch"], batches[r["batch"]][0]+r["vertices"][0]) for r in panels}
    paired = []
    for row in panels:
        if any((a, batches[row["batch"]][0]+row["vertices"][0]) not in accepted for a in row["alias_batches"]):
            row["reasons"] = ["near/far alias failed geometry certification"]
            rejected.append(row)
        else:
            paired.append(row)
    panels = paired
    if stage == 3:
        from benten_surface_offsets import preserve_front_layers, preserves_layer_gap
        panels, removed = preserve_front_layers(panels, objects, batches, vertices,
                                                indices, owner_groups, coverage, OFFSET)
        rejected.extend(removed)
        if {(r["object"], r["batch"], r["triangles"][0]) for r in panels if "distance" in r} != window_distances.keys():
            raise ValueError("Benten window stack failed the shared panel checks")
    panels.sort(key=lambda r: (r["batch"], r["triangles"][0]))
    if stage == 1:
        from poster_offset_assets import certify
        panels.extend(certify(objects, batches, vertices, indices,
                              group_for, occluders, coverage, sphere, OFFSET))
    records = []
    for i, row in enumerate(panels):
        alias = 0
        for j, other in enumerate(panels[:i]):
            if (other["batch"] in row["alias_batches"] and
                    batches[other["batch"]][0]+other["vertices"][0] == batches[row["batch"]][0]+row["vertices"][0]):
                alias = j + 1
                break
        record = [row["object"], row["batch"], row["triangles"][0] * 3,
                  row["vertices"][0], 4, alias, row["flags"]]
        if row.get("distance", OFFSET) != OFFSET:
            record.append(row["distance"])
        records.append(record)
    # Every shared storage alias is represented, so paged and shared layouts
    # receive the same correction and never move an unaudited face.
    for row in panels:
        for alias in row["alias_batches"]:
            if not any(other["batch"] == alias and batches[other["batch"]][0]+other["vertices"][0] ==
                       batches[row["batch"]][0]+row["vertices"][0] for other in panels):
                raise ValueError("An accepted panel has an unaudited storage alias")
    touched = {batches[r["batch"]][0] + v for r in panels for v in r["vertices"]}
    # Opposite artwork faces move apart. Benten also has stacked window
    # layers: their root gains clearance to the wall, while moving upper
    # layers together preserves their existing relative depth ordering.
    displacement = {}
    for row in panels:
        vo, io, *_ = batches[row["batch"]]
        tri = vertices[vo + indices[io+3*row["triangles"][0]:io+3*row["triangles"][0]+3]]
        n = np.cross(tri[1]-tri[0], tri[2]-tri[0]);n /= np.linalg.norm(n)
        for v in row["vertices"]:displacement[vo+v] = n*row.get("distance", OFFSET)
    for row in panels:
        moving = touched.intersection(row["backing_vertices"])
        row["moving_opposite_backing"] = sorted(moving)
        if moving:
            delta = displacement[batches[row["batch"]][0]+row["vertices"][0]]
            parallel = [v for v in moving if displacement[v] @ delta >
                        -.999 * np.linalg.norm(delta) * np.linalg.norm(displacement[v])]
            if parallel and (stage != 3 or not all(
                    preserves_layer_gap(delta, displacement[v], "distance" in row) for v in parallel)):
                raise ValueError("A selected panel's backing would move in the same direction")
            if parallel:
                row["moving_parallel_backing"] = parallel
                row["moving_opposite_backing"] = sorted(moving-set(parallel))
    return dict(stage=stage, key=key, bank_sha256=hashlib.sha256(data).hexdigest(), offset=OFFSET,
                reviewed_static_objects=sum(map(len, owner_groups.values())),
                excluded_movable_objects=len(excluded), records=records,
                panels=panels, rejected=rejected,
                families=dict(collections.Counter(r["name"] for r in panels)))


def emit(reports):
    text = "/* Generated by sign_offset_assets.py. Bank-bound surface indices and optional layer offsets. */\n"
    for report in reports:
        stage = report["stage"]
        text += f"static const StageSignOffset stage{stage}_sign_offsets[]={{\n"
        text += "".join("    {" + ",".join(map(str, row[:4]+row[5:])) + "},\n" for row in report["records"])
        text += "};\n"
    text += "static const StageSignSet stage_sign_sets[]={\n"
    for r in reports:
        text += f"    {{0x{r['key']:08x}u,{len(r['records'])},stage{r['stage']}_sign_offsets}},\n"
    return text + "};\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    reports = [calibrate(args.assets / f"stage{s}.jgs") for s in (1,2,3,5,6)]
    args.out.write_text(emit(reports))
    args.report.write_text(json.dumps(reports, indent=2) + "\n")
    for r in reports:
        print(json.dumps(dict(stage=r["stage"],panels=len(r["panels"]),rejected=len(r["rejected"]),families=r["families"])), flush=True)


if __name__ == "__main__":
    main()
