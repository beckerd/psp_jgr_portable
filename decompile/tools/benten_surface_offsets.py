"""Keep stationary foreground trim clear of Benten's load-time facade offsets.

The geometry proof in sign_offset_assets selects individual thin quads.
Some windows have several layers. Moving a rear detail towards stationary
front trim can create a new depth conflict, even without crossing it.
Keep those rears fixed unless the complete overlapping front moves with them.
This is an offline check; the game still only translates the certified quads.
"""
import numpy as np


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
                delta[vo+v] = n*offset
        rejected_storage = set()
        for row in panels:
            vo, io, *_ = batches[row['batch']]
            d = delta[vo+row['vertices'][0]];n = d/offset
            obj = objects[row['object']]
            ix, ts, ns = sources[obj[7], obj[6]]
            chosen = vertices[vo+indices[io+3*row['triangles'][0]:io+3*row['triangles'][0]+6].reshape(-1, 3)]
            heights = np.sum((ts-chosen[0, 0])*n, axis=2)
            candidates = np.flatnonzero((np.abs(np.sum(ns*n, axis=1)) > .9999) &
                                       (heights.min(1) >= .002) &
                                       (heights.max(1) <= offset+.25))
            for si in candidates:
                # Paged geometry also needs the full front selected; the
                # alias certification already binds every shared reference.
                if all(v in delta and np.linalg.norm(delta[v]-d) < .0001 for v in ix[si]):
                    continue
                face = ts[si] if ns[si] @ n > 0 else ts[si, ::-1]
                if max(coverage(t, np.array([face]), -offset-.25, -.002)[0]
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
