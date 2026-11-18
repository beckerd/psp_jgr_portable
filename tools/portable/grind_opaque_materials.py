"""Bake low-frequency paint and lighting into Grind Square's distant building meshes."""
import struct
from collections import defaultdict

import numpy as np

from grind_far_surfaces import city_clamp_mask, sampler
from grind_window_shading import VERTEX, triangle_samples


# The first 82 authored records contain the city blocks (400-unit LOD).
# The remaining records are the separately admitted street details and signs.
def building_object(obj):
    return obj[6] == 2 and 1 <= obj[7] <= 82


def mip_chain(image):
    chain = [image[:, :, :3]]
    while max(chain[-1].shape[:2]) > 1:
        source = chain[-1]
        h, w, channels = source.shape
        sy, sx = min(h, 2), min(w, 2)
        chain.append(source.reshape(h // sy, sy, w // sx, sx, channels).mean(axis=(1, 3)))
    return chain


def shade_triangles(vertices, triangles, mips, samples, texture=None):
    """Fit broad colour variation on each triangle, weighted at shared corners."""
    uv = np.array([p[:2] for p in vertices])
    color = np.array([[(p[2] >> shift) & 255 for shift in (0, 8, 16)] for p in vertices])
    xyz = np.array([p[3:] for p in vertices])
    if not np.isfinite(uv).all() or not np.isfinite(xyz).all():
        raise ValueError('Non-finite distant building vertex')
    clamp_mask = city_clamp_mask(uv, texture) if texture is not None else 0
    height, width = mips[0].shape[:2]
    # Average repeated brick/window patterns before sampling; otherwise a
    # regular fitting lattice aliases to a particular row of windows. Choose
    # the mip per triangle, so a small atlas island retains its own colours.
    span = np.max(np.ptp(uv[triangles], axis=1) * [width, height], axis=1)
    levels = np.clip(np.ceil(np.log2(np.maximum(span / 8, 1))), 0, len(mips)-1).astype(int)
    rgb = np.zeros(color.shape, dtype=float)
    weights = np.zeros(len(vertices))
    inverse = np.linalg.pinv(samples)
    for tri, level in zip(triangles, levels):
        texcoords = np.einsum('ij,jk->ik', samples, uv[tri])
        light = np.einsum('ij,jk->ik', samples, color[tri])
        observed = sampler(mips[level], texcoords, clamp_mask) * light / 255
        fitted = np.einsum('ij,jk->ik', inverse, observed)
        area = np.linalg.norm(np.cross(xyz[tri[1]]-xyz[tri[0]], xyz[tri[2]]-xyz[tri[0]]))
        if area > 0:
            np.add.at(rgb, tri, fitted * area)
            np.add.at(weights, tri, area)
    used = weights > 0
    rgb[used] /= weights[used, None]
    rgb[~used] = color[~used]
    rgb = np.clip(np.rint(rgb), 0, 255).astype(int)
    packed = []
    for vertex, (r, g, b) in zip(vertices, rgb):
        rgba = (vertex[2] & 0xff000000) | int(r | (g << 8) | (b << 16))
        packed.append(VERTEX.pack(0, 0, rgba, *vertex[3:]))
    return packed


def bake_building_materials(objects, batches, vertices, indices, textures):
    vertex_start, index_start = len(vertices), len(indices)
    samples = triangle_samples(12, 1/3)
    chains = {}
    owners = np.zeros(len(batches), dtype=int)
    for obj in objects:
        owners[obj[4]:obj[4]+obj[5]] += 1
    changes = []
    for oi, obj in enumerate(objects):
        if not building_object(obj):
            continue
        groups = defaultdict(list)
        for bi in range(obj[4], obj[4]+obj[5]):
            vo, io, nv, ni, texture, flags = batches[bi]
            if not ni or owners[bi] != 1 or flags & ~(2 | 4 | 8):
                continue
            # These patterned surfaces are visible beside the playable street
            # even while the source renderer selects the far building.
            if ((texture == 6 and obj[7] in (3, 4)) or (oi, texture) in ((703, 133), (772, 12))):
                continue
            rows = list(VERTEX.iter_unpack(vertices[vo*24:(vo+nv)*24]))
            # Keep flat street paving at the base of mixed city blocks.
            if max(row[4] for row in rows) <= 3:
                continue
            ix = np.frombuffer(indices, '<u2', ni, io*2).copy()
            if flags & 4:
                packed = [VERTEX.pack(0, 0, row[2], *row[3:]) for row in rows]
            else:
                if texture not in chains:
                    chains[texture] = mip_chain(textures[texture])
                packed = shade_triangles(rows, ix.reshape(-1, 3), chains[texture], samples, texture)
            groups[flags | 4].append((bi, packed, ix))

        # One packet per matching opaque raster state in this object. Keep its
        # original admission/occlusion unit and every independent alpha slot.
        for flags, parts in groups.items():
            if len(parts) == 1 and batches[parts[0][0]][5] & 4:
                continue
            unique, joined = {}, bytearray()
            ni = sum(len(ix) for _, _, ix in parts)
            if ni > 65535:
                raise ValueError('Distant material index count exceeds JGS batch capacity')
            for bi, packed, ix in parts:
                for k in ix:
                    vertex = packed[k]
                    index = unique.setdefault(vertex, len(unique))
                    joined.extend(struct.pack('<H', index))
            vo, io = len(vertices)//24, len(indices)//2
            for vertex in unique:
                vertices.extend(vertex)
            indices.extend(joined)
            before = [list(batches[bi]) for bi, _, _ in parts]
            first = parts[0][0]
            batches[first] = [vo, io, len(unique), ni, batches[first][4], flags]
            for bi, _, _ in parts[1:]:
                batches[bi][3] = 0
            changes.append(dict(object=oi, slots=[bi for bi, _, _ in parts], before=before))
    return dict(groups=changes, added_vertex_bytes=len(vertices)-vertex_start,
                added_index_bytes=len(indices)-index_start)
