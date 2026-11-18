"""Prepare vertex colours for the three low-frequency far window backings."""
import struct

import numpy as np

from grind_far_surfaces import city_clamp_mask, sampler


VERTEX = struct.Struct('<2fI3f')
BACKING_TEXTURES = (130, 131, 132)


def triangle_samples(steps, inset):
    # Offset the lattice into the triangle. Use a finer, separate lattice
    # for verification so error between the fitting samples is measured.
    return np.array([[(i + inset) / steps, (j + inset) / steps,
                      1 - (i + j + 2 * inset) / steps]
                     for i in range(steps) for j in range(steps - i)])


def fit_backing(packed, indices, image, fit, check, texture=None):
    rows = list(VERTEX.iter_unpack(packed))
    uv = np.array([row[:2] for row in rows])
    rgba = np.array([[(row[2] >> shift) & 255 for shift in (0, 8, 16, 24)]
                     for row in rows])
    if not np.isfinite(uv).all():
        return None
    triangles = np.asarray(indices).reshape(-1, 3)
    clamp_mask = city_clamp_mask(uv, texture) if texture is not None else 0

    def observations(samples):
        weights = np.zeros((len(triangles), len(samples), len(rows)))
        for corner in range(3):
            weights[np.arange(len(triangles)), :, triangles[:, corner]] += samples[:, corner]
        weights = weights.reshape(-1, len(rows))
        sample_uv = np.einsum('ij,jk->ik', weights, uv)
        lighting = np.einsum('ij,jk->ik', weights, rgba[:, :3])
        colors = sampler(image, sample_uv, clamp_mask)[:, :3] * lighting / 255.
        return weights, colors

    weights, target = observations(fit)
    # Fit all triangles together so shared corners get one colour.
    rgb = np.clip(np.rint(np.linalg.lstsq(weights, target, rcond=None)[0]), 0, 255)
    weights, target = observations(check)
    error = np.einsum('ij,jk->ik', weights, rgb) - target
    rms = float(np.sqrt(np.mean(error**2)))
    peak = float(np.max(np.abs(error)))
    if not (rms <= 5 and peak <= 28):
        return None
    result = bytearray(packed)
    for i, (red, green, blue) in enumerate(rgb.astype(int)):
        color = int(red | (green << 8) | (blue << 16)) | (rows[i][2] & 0xff000000)
        struct.pack_into('<I', result, i * VERTEX.size + 8, color)
    return result, rms, peak


def bake_window_backings(objects, batches, vertices, indices, textures):
    fit = triangle_samples(6, 1/3)
    check = triangle_samples(24, .125)
    changes = []
    eligible = {i for i in BACKING_TEXTURES if i < len(textures)
                and textures[i].shape == (32, 32, 4) and np.all(textures[i][:, :, 3] == 255)}
    # A batch table entry shared with another placement cannot have its
    # material changed independently. Vertex/index sharing is safe because
    # we copy vertices and retain the original indices.
    owners = np.zeros(len(batches), dtype=int)
    for obj in objects:
        owners[obj[4]:obj[4]+obj[5]] += 1
    initial_bytes = len(vertices)
    for oi, obj in enumerate(objects):
        if obj[6] != 2 or not obj[7]:
            continue
        for bi in range(obj[4], obj[4] + obj[5]):
            vo, io, nv, ni, tex, flags = batches[bi]
            if tex not in eligible or flags & (1 | 4 | 16) or owners[bi] != 1 or not ni:
                continue
            ix = struct.unpack_from(f'<{ni}H', indices, 2 * io)
            result = fit_backing(vertices[vo*24:(vo+nv)*24], ix, textures[tex], fit, check, tex)
            if result is None:
                continue
            replacement, rms, peak = result
            batches[bi][0] = len(vertices) // VERTEX.size
            batches[bi][5] |= 4
            vertices.extend(replacement)
            changes.append(dict(object=oi, batch=bi, texture=tex, source_vertex_offset=vo, triangles=ni//3,
                                rms_error=rms, peak_error=peak))
    return dict(batches=changes, added_vertex_bytes=len(vertices)-initial_bytes)
