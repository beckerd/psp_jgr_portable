"""Keep stationary foreground trim clear of Benten's load-time facade offsets.

The geometry proof in sign_offset_assets selects individual thin quads.
Some windows have several layers. Moving a rear detail towards stationary
front trim can create a new depth conflict, even without crossing it.
Keep those rears fixed unless the complete overlapping front moves with them.
This is an offline check; the game still only translates the certified quads.
"""
import numpy as np

from audit_wall_shadows import overlap
from jgs_instances import expand_world_vertices


def preserves_layer_gap(front, rear, stepped):
    """Moving a stacked panel must preserve its clearance along the common normal."""
    if np.linalg.norm(front - rear) < .0001:
        return True
    if not stepped:
        return False
    normal = rear / np.linalg.norm(rear)
    advance = front @ normal
    return advance >= np.linalg.norm(rear) and np.linalg.norm(front - advance * normal) < .0001


def window_stack_distances(data, objects, batches, vertices, indices, coverage):
    """Certify the three lit rows and two dark inset panes on this repeated facade."""
    world_batches, world = expand_world_vertices(data, objects, batches, vertices)
    faces, owners, first = [], [], {}
    for oi, obj in enumerate(objects):
        for bi in range(obj[4], obj[4] + obj[5]):
            vo, io, _, ni, _, _ = world_batches[bi]
            first[bi] = len(faces)
            faces.extend(world[vo + indices[io:io+ni].reshape(-1, 3)])
            owners.extend([oi] * (ni // 3))
    faces, owners = np.array(faces), np.array(owners)
    low, high = faces.min(1), faces.max(1)
    distances = {}
    for oi, obj in enumerate(objects):
        if obj[6] != 0 or not 229 <= obj[7] <= 234:
            continue
        panes, rows = obj[4], obj[4] + 4
        if (obj[5] != 5 or batches[panes][2:] != (8, 12, 107, 0)
                or batches[rows][2:] != (65, 123, 244, 8)):
            raise ValueError("Unexpected Benten window facade")
        # The last batch contains both the lit windows and the uninterrupted
        # wall behind them. Two dark panes overlap only the upper lit row.
        wall = faces[first[rows]+24:first[rows]+27]
        upper = faces[first[rows]+6:first[rows]+8]
        far = [j for j, o in enumerate(objects) if o[7] == obj[7] and o[6] == 2]
        if len(far) != 1 or objects[far[0]][5] != 1 or batches[objects[far[0]][4]][2:] != (32, 48, 244, 8):
            raise ValueError("Unexpected Benten distant facade")
        # Two units between neighboring layers clears the moving-camera depth
        # test through the near LOD. Tag 4 on chain 4 follows its window row.
        layers = [(rows, i, wall, (.009, .013), 2.) for i in (2, 4, 6)]
        layers.extend((panes, i, upper, (.006, .010), 4.) for i in (0, 2))
        for batch, start, backing, gap, distance in layers:
            quad = faces[first[batch]+start:first[batch]+start+2]
            if any(coverage(t, backing, *gap)[0] < .999 for t in quad):
                raise ValueError("Benten window layer lost its backing")
            allowed = set(range(first[panes], first[panes]+4)) if batch == rows and start == 6 else set()
            for face in quad:
                n = np.cross(face[1]-face[0], face[2]-face[0])
                n /= np.linalg.norm(n)
                pad = distance + .25
                nearby = np.flatnonzero(np.all(low <= face.max(0)+pad, axis=1)
                                        & np.all(high >= face.min(0)-pad, axis=1)
                                        & (owners != far[0]))
                for j in nearby:
                    hit = overlap(face, n, faces[j], pad)
                    if hit and hit[2] > .001 and j not in allowed:
                        raise ValueError("Unexpected surface in Benten window sweep")
            distances[oi, batch, start] = distance
    if len(distances) != 30:
        raise ValueError("Incomplete Benten window stacks")
    return distances


def preserve_front_layers(panels, objects, batches, vertices, indices,
                          owner_groups, coverage, offset):
    sources = {}
    for row in panels:
        obj = objects[row['object']]
        key = obj[7], obj[6]
        if key in sources:
            continue
        faces = []
        for oi in owner_groups[key]:
            o = objects[oi]
            for bi in range(o[4], o[4]+o[5]):
                vo, io, _, ni, _, flags = batches[bi]
                if flags & 20:
                    continue
                faces.extend(vo+indices[io:io+ni].reshape(-1, 3))
        ix = np.array(faces)
        ts = vertices[ix]
        ns = np.cross(ts[:, 1]-ts[:, 0], ts[:, 2]-ts[:, 0])
        ns /= np.maximum(np.linalg.norm(ns, axis=1)[:, None], 1e-20)
        sources[key] = ix, ts, ns
    removed = []
    while True:
        delta = {}
        for row in panels:
            vo, io, *_ = batches[row['batch']]
            tri = vertices[vo+indices[io+3*row['triangles'][0]:io+3*row['triangles'][0]+3]]
            n = np.cross(tri[1]-tri[0], tri[2]-tri[0]);n /= np.linalg.norm(n)
            for v in row['vertices']:
                delta[vo+v] = n*row.get('distance', offset)
        rejected_storage = set()
        for row in panels:
            vo, io, *_ = batches[row['batch']]
            distance = row.get('distance', offset)
            d = delta[vo+row['vertices'][0]];n = d/distance
            obj = objects[row['object']]
            ix, ts, ns = sources[obj[7], obj[6]]
            chosen = vertices[vo+indices[io+3*row['triangles'][0]:io+3*row['triangles'][0]+6].reshape(-1, 3)]
            heights = np.sum((ts-chosen[0, 0])*n, axis=2)
            candidates = np.flatnonzero((np.abs(np.sum(ns*n, axis=1)) > .9999) &
                                       (heights.min(1) >= .002) &
                                       (heights.max(1) <= distance+.25))
            for si in candidates:
                # Paged geometry also needs the full front selected; the
                # alias certification already binds every shared reference.
                if all(v in delta and preserves_layer_gap(delta[v], d, 'distance' in row)
                       for v in ix[si]):
                    continue
                face = ts[si] if ns[si] @ n > 0 else ts[si, ::-1]
                if max(coverage(t, np.array([face]), -distance-.25, -.002)[0]
                       for t in chosen) <= .001:
                    continue
                rejected_storage.add(vo+row['vertices'][0])
                break
        if not rejected_storage:
            return panels, removed
        kept = []
        for row in panels:
            if batches[row['batch']][0]+row['vertices'][0] in rejected_storage:
                row['reasons'] = ['offset would narrow clearance to stationary front trim']
                removed.append(row)
            else:
                kept.append(row)
        panels = kept
