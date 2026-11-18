"""Remove redundant triangles from opaque, authored Grind Square building LODs."""
import struct
from collections import Counter

from grind_opaque_materials import building_object

import numpy as np

VERTEX = struct.Struct('<2fI3f')


def fan_boundary(star, center):
    """Order the opposite edges of a single consistently wound one-ring."""
    following = {}
    previous = {}
    for tri in star:
        pos = tri.index(center)
        a, b = tri[(pos + 1) % 3], tri[(pos + 2) % 3]
        if a in following or b in previous:
            return None
        following[a] = b
        previous[b] = a
    starts = set(following) - set(previous)
    if len(starts) > 1:
        return None
    closed = not starts
    start = next(iter(starts)) if starts else next(iter(following))
    ring = [start]
    for _ in range(len(star)):
        dest = following.get(ring[-1])
        if dest is None or dest in ring:
            if closed and dest == start and len(ring) == len(star):
                return ring, True
            return None
        ring.append(dest)
    return (ring, False) if not closed else None


def flatten_fan(triangles, center, positions, attributes, textured, color_error):
    """Collapse an affine, convex plane patch onto one of its existing corners."""
    star = [tri for tri in triangles if center in tri]
    if len(star) < 2:
        return None
    boundary = fan_boundary(star, center)
    if boundary is None:
        return None
    ring, closed = boundary
    p = positions[ring] - positions[center]
    if len(p) < 3:
        return None
    if not closed:
        # Exterior edges may lose a point only when the same straight edge
        # joins its two neighbours; concave notches and holes keep their rims.
        line = p[-1] - p[0]
        length = np.linalg.norm(line)
        if length < .001 or p[0] @ p[-1] >= 0 or np.linalg.norm(np.cross(line, p[0])) > length * .001:
            return None
    crosses = np.cross(p[:-1], p[1:])
    if closed:
        crosses = np.vstack((crosses, np.cross(p[-1], p[0])))
    lengths = np.linalg.norm(crosses, axis=1)
    normal = crosses[np.argmax(lengths)]
    if lengths.max() < .001:
        return None
    normal = normal / lengths.max()
    areas = np.einsum('ij,j->i', crosses, normal)
    if areas.min() <= 1.e-7 or np.abs(np.einsum('ij,j->i', p, normal)).max() > .001:
        return None
    # Use convexity and full boundary winding to rule out overlapped fans.
    u = p[np.argmax(np.linalg.norm(p, axis=1))]
    u = u / np.linalg.norm(u)
    basis = np.stack((u, np.cross(normal, u)), axis=1)
    xy = np.einsum('ij,jk->ik', p, basis)
    for i in range(len(xy)):
        a = xy[i]
        delta = xy[(i + 1) % len(xy)] - a
        crosses = delta[0] * (xy[:, 1] - a[1]) - delta[1] * (xy[:, 0] - a[0])
        if crosses.min() < -max(.00001, np.linalg.norm(delta) * .001):
            return None
    # An affine attribute field gives the same interpolated colour and UV
    # across either triangulation, even for a perspective-correct draw.
    offsets = attributes[ring] - attributes[center]
    gradient = np.linalg.lstsq(xy, offsets, rcond=None)[0]
    error = np.max(np.abs(np.einsum('ij,jk->ik', xy, gradient) - offsets), axis=0)
    if (textured and np.max(error[:2]) > .00001) or np.max(error[2:5]) > color_error or error[5] > .49:
        return None
    for target in ([ring[0]] if not closed else ring):
        replaced = []
        new_area = 0.
        for tri in star:
            new = tuple(target if i == center else i for i in tri)
            if len(set(new)) != 3:
                continue
            a, b, c = positions[list(new)]
            area = np.cross(b - a, c - a) @ normal
            if area <= 1.e-7:
                break
            new_area += area
            replaced.append(new)
        else:
            if len(replaced) < len(star) and abs(new_area - sum(areas)) <= max(.0001, sum(areas) * .00001):
                return target
    return None


def simplify_indices(vertices, indices, textured):
    # Screen-space rasterization uses GEQUAL. For identical triangles with
    # the same winding in the same opaque draw, only the final copy matters.
    rows = list(VERTEX.iter_unpack(vertices))
    positions = np.array([r[3:] for r in rows])
    attributes = np.array([[r[0], r[1], *[(r[2] >> shift) & 255 for shift in (0, 8, 16, 24)]]
                           for r in rows])
    triangles, seen = [], set()
    for offset in range(len(indices) - 3, -1, -3):
        tri = tuple(indices[offset:offset + 3])
        corners = tuple(rows[i][3:] for i in tri)
        if len(set(corners)) != 3:
            continue
        key = min(corners, corners[1:] + corners[:1], corners[2:] + corners[:2])
        if key not in seen:
            seen.add(key)
            triangles.append(tri)
    triangles.reverse()
    # A ridge can share a corner with a separately triangulated wall. Keep
    # the ridge intact while simplifying a truly straight edge of that wall.
    planes = {}
    for j, tri in enumerate(triangles):
        a, b, c = positions[list(tri)]
        normal = np.cross(b-a, c-a)
        length = np.linalg.norm(normal)
        if length < .001:
            continue
        normal /= length
        key = (*np.rint(normal*1000), round(float(a @ normal)*10))
        planes.setdefault(key, []).append(j)
    for slots in planes.values():
        if len(slots) < 2:
            continue
        # Nearby baked RGB values (within 7 levels per channel) can share a
        # corner. Textured colour, UV and all alpha seams stay exact.
        remap, canonical = {}, {}
        for slot in slots:
            for i in triangles[slot]:
                u, v, rgba, x, y, z = rows[i]
                if textured:
                    key = (x, y, z, rgba, u, v)
                else:
                    key = (x, y, z, rgba >> 24, (rgba & 255) // 8, ((rgba >> 8) & 255) // 8,
                           ((rgba >> 16) & 255) // 8)
                remap[i] = canonical.setdefault(key, i)
        patches = {j: tuple(remap[i] for i in triangles[j]) for j in slots}
        position_touches = Counter(rows[i][3:] for j in slots for i in triangles[j])
        # Limit each triangle neighbourhood to one re-triangulation so colour
        # error cannot accumulate. Unrelated primitives keep their exact slots.
        touched = set()
        for center in sorted(set(remap.values())):
            affected = [j for j, tri in patches.items() if center in tri]
            star = [patches[j] for j in affected]
            # Other colours can split the same physical edge. Removing its
            # middle from just one side leaves a T-junction and loses the
            # converter's complete-polygon occlusion certificate.
            if len(star) != position_touches[rows[center][3:]]:
                continue
            if len(star) < 2 or any(touched.intersection(t) for t in star):
                continue
            target = flatten_fan(star, center, positions, attributes, textured, .49 if textured else 6)
            if target is None:
                continue
            touched.update(i for tri in star for i in tri)
            for j in affected:
                tri = tuple(target if i == center else i for i in patches[j])
                triangles[j] = tri if len(set(tri)) == 3 else None
    triangles = [tri for tri in triangles if tri is not None]
    if len(triangles) * 3 == len(indices):
        return indices
    return tuple(i for t in triangles for i in t)


def simplify_opaque_shells(objects, batches, vertices, indices):
    owners = Counter(i for o in objects for i in range(o[4], o[4] + o[5]))
    changes = []
    for oi, obj in enumerate(objects):
        if not building_object(obj):
            continue
        for bi in range(obj[4], obj[4] + obj[5]):
            vo, io, nv, ni, texture, flags = batches[bi]
            if flags & ~(2 | 4 | 8) or owners[bi] != 1 or ni < 6 or ni % 3:
                continue
            orig = struct.unpack_from(f'<{ni}H', indices, io * 2)
            new = simplify_indices(vertices[vo * VERTEX.size:(vo + nv) * VERTEX.size], orig, not (flags & 4))
            if len(new) == ni:
                continue
            batches[bi][1] = len(indices) // 2
            batches[bi][3] = len(new)
            indices.extend(struct.pack(f'<{len(new)}H', *new))
            changes.append(dict(object=oi, record=obj[7], batch=bi, source_index_offset=io,
                                triangles_before=ni // 3, triangles_after=len(new) // 3))
    return dict(batches=changes, triangles_removed=sum(q['triangles_before'] - q['triangles_after'] for q in changes))
