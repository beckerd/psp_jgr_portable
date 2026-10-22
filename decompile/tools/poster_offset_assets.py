"""Certify the two Shibuya bridge posters without changing their draw paths.

The red screen is a stack of existing display planes, not one atlas rectangle.
Translate that stack together; retain its frame, backing and layer ordering.
The white poster has a separate far mesh with one front corner also used by
its side edge. That existing corner follows the front; no vertex is added.
Only indices and validation metadata leave this offline audit.
"""
import numpy as np


def certify(objects, batches, vertices, indices, groups, occluders,
            coverage, sphere, offset):
    def tris(batch, first=0, count=None):
        vo, io, _, ni, _, _ = batches[batch]
        count = ni//3-first if count is None else count
        return vertices[vo+indices[io+3*first:io+3*(first+count)].reshape(-1, 3)]

    def normal(t):
        n = np.cross(t[1]-t[0], t[2]-t[0])
        assert np.linalg.norm(n) > 1e-5
        return n/np.linalg.norm(n)

    # Explicit complete-bank selections: only the photographed white front
    # (both LODs), and every plane in the photographed red display stack.
    white = [(614, 1661, 0), (1739, 4190, 0)]
    display = [(715+i, 1919+i, t) for i in range(19)
               for t in (range(0, 4, 2) if i == 14 else (0,))]
    selected = white+display
    selected_batches = {b for _, b, _ in display}
    assert len(selected) == 22 and offset == .25
    assert objects[614][7] == objects[1739][7] == 604
    assert objects[614][6] == 0 and objects[1739][6] == 2
    for a, b in zip(tris(1661, 0, 2), tris(4190, 0, 2)):
        assert np.max(abs(a-b)) < .001
    root = tris(1919)
    root_normal = normal(root[0])
    backing = tris(1939, 8, 2)
    root_proofs = [coverage(t, backing, .02, .025) for t in root]
    # The authored red plane overhangs its close backing by about 1%;
    # moving the complete plane preserves that edge without tessellation.
    assert min(p[0] for p in root_proofs) >= .98
    assert batches[1919][2:] == (4, 6, 0, 12)
    assert objects[734][7] == 695 and batches[1939][5] == 4
    fixed_screen = np.concatenate([tris(b) for oi, o in enumerate(objects)
                                   if o[7] == 695 for b in range(o[4], o[4]+o[5])
                                   if b not in selected_batches])
    rows = []
    for oi, bi, ti in selected:
        o = objects[oi]
        vo, io, nv, ni, tex, flags = batches[bi]
        screen = bi in selected_batches
        assert o[4] <= bi < o[4]+o[5] and o[6] in (0, 2)
        assert o[7] == (695 if screen else 604)
        if screen:
            assert flags in (1, 9, 12) and nv == (8 if bi == 1933 else 4)
        else:
            assert tex == 13 and flags == 0
        ix = indices[io:io+ni].reshape(-1, 3)
        chosen = ix[ti:ti+2]
        used = np.unique(chosen)
        assert len(used) == 4 and used[-1]-used[0] == 3
        ts = tris(bi, ti, 2)
        n = normal(ts[0])
        assert n @ normal(ts[1]) > .999999 and abs(n[1]) < .0001
        assert np.max(abs(np.sum((ts-ts[0, 0])*n, axis=-1))) < .003
        shared = set(used).intersection(np.delete(ix, (ti, ti+1), axis=0).ravel())
        assert shared == ({2} if bi == 4190 else set())
        if shared:
            assert set(np.where(np.any(ix == 2, axis=1))[0]) == {0, 10, 11}
        absolute = set(vo+used)
        aliases = []
        for bj, (ov, ox, onv, oni, _, of) in enumerate(batches):
            if bj != bi and ov < vo+nv and ov+onv > vo:
                overlap = absolute.intersection(ov+indices[ox:ox+oni])
                if overlap:
                    # Alternate display images reuse identical geometry.
                    # All references must move, exactly once per storage.
                    assert screen and bj in selected_batches and overlap == absolute
                    assert (ov, onv, oni, of) == (vo, nv, ni, flags)
                    assert np.array_equal(indices[ox:ox+oni], ix.ravel())
                    aliases.append(bj)
        if screen:
            assert n @ root_normal > .99999999
            proofs = root_proofs
            backing_ids = indices[batches[1939][1]+24:batches[1939][1]+30]+batches[1939][0]
            fixed = fixed_screen
        else:
            rear = tris(bi, 6, 2)[:, ::-1]
            proofs = [coverage(t, rear, .99, 1.01) for t in ts]
            assert min(p[0] for p in proofs) >= .98
            backing_ids = indices[io+18:io+24]+vo
            fixed = np.delete(tris(bi), (0, 1), axis=0)
        # Moving screen planes are deliberately excluded: their relative
        # gaps stay fixed. No stationary frame face may be crossed.
        fixed = np.concatenate((fixed, fixed[:, ::-1]))
        ahead = max(coverage(t, fixed, -.251, -.002)[0] for t in ts)
        assert ahead <= .001, (bi, ti, 'frame in offset path', ahead)
        p = vertices[vo+used].astype(np.float32)
        t = ts[0].astype(np.float32)
        delta = normal(t)*np.float32(offset)
        moved = (p+delta).astype(float)
        c, radius = sphere(vertices[vo:vo+nv])
        checks = dict(object_sphere=np.all(np.linalg.norm(moved-np.array(o[:3]), axis=1) <= o[3]),
                      batch_sphere=np.all(np.linalg.norm(moved-c, axis=1) <= radius),
                      visibility_group=np.all(np.linalg.norm(moved-groups[oi][0], axis=1) <= groups[oi][1]),
                      clip_spheres=True)
        assert checks['visibility_group'], (oi, 'visibility group exceeded')
        for step in (96, 192):
            for start in {(3*ti)//step*step, (3*ti+5)//step*step}:
                c, radius = sphere(vertices[vo+ix.ravel()[start:start+step]])
                local = np.intersect1d(used, ix.ravel()[start:start+step])
                shifted = vertices[vo+local].astype(np.float32)+delta
                if not np.all(np.linalg.norm(shifted-c, axis=1) <= radius):
                    checks['clip_spheres'] = False
        assert not any(oi in (owner, alias-1) for owner, alias, _ in occluders)
        gaps = [g for proof in proofs for g in proof[2]]
        rows.append(dict(name='bridge red display stack' if screen else 'bridge white poster',
                         object=oi, batch=bi, texture=tex, lod=o[6], triangles=[ti, ti+1],
                         vertices=list(map(int, used)), flags=flags, alias_batches=aliases,
                         coverage_min=float(min(p[0] for p in proofs)),
                         coverage_required=.98,
                         coverage_mode='backed root of rigid display stack' if screen else 'front within opposing rear',
                         gap=[min(gaps), max(gaps)], backing_vertices=sorted(set(map(int, backing_ids))),
                         ahead_coverage=float(ahead), shared_side_corner=sorted(map(int, shared)),
                         sphere_bounds_preserved={k:bool(v) for k, v in checks.items()},
                         grow_bounds=[k for k, good in checks.items() if not good]))
    return rows
