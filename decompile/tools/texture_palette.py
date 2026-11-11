"""Independent integer reference for setup's colour-preserving RGBA palette.

The image is already resized. Preserve up to 256 distinct colours exactly;
larger images use weighted median cuts in premultiplied colour/alpha space.
"""
import numpy as np


def quantize_rgba(image):
    rgba = np.array(image.convert('RGBA'), dtype=np.uint8).reshape(-1, 4)
    if not 0 < len(rgba) <= 1024*1024:
        raise ValueError('palette input exceeds setup image bounds')
    transparent = np.flatnonzero(rgba[:, 3] == 0)
    if len(transparent):
        rgba[transparent, :3] = rgba[transparent[0], :3]
    rgba = rgba.astype(np.int64)
    packed = np.sum(rgba << np.array([0, 8, 16, 24]), axis=1)
    colors, inverse, counts = np.unique(packed, return_inverse=True, return_counts=True)
    values = (colors[:, None] >> np.array([0, 8, 16, 24])) & 255
    palette = np.zeros((256, 4), dtype=np.uint8)
    if len(colors) <= 256:
        palette[:len(colors)] = values
        return palette.tobytes(), inverse.astype(np.uint8).tobytes()

    def channels(v):
        return np.column_stack(((v[:, :3]*v[:, 3, None]+127)//255, v[:, 3]*2))

    def groups(v):
        a = v[:, 3]
        return np.where(a == 0, 0, np.where(a <= 32, 1, np.where(a < 255, 2, 3)))

    coords, classes = channels(values), groups(values)

    def box(ids):
        ranges = np.ptp(coords[ids], axis=0)
        axis = int(np.argmax(ranges))
        score = int(counts[ids].sum())*int(ranges[axis])**2 if len(ids) > 1 else 0
        return ids, axis, score

    boxes = [box(np.flatnonzero(classes == k)) for k in range(4) if np.any(classes == k)]
    while len(boxes) < 256:
        chosen = max(range(len(boxes)), key=lambda i: boxes[i][2])
        ids, axis, score = boxes[chosen]
        if not score:
            break
        ids = ids[np.lexsort((colors[ids], coords[ids, axis]))]
        split = min(len(ids)-1, int(np.searchsorted(np.cumsum(counts[ids]),
                                                 (int(counts[ids].sum())+1)//2))+1)
        boxes[chosen] = box(ids[:split])
        boxes.append(box(ids[split:]))
    for i, (ids, _, _) in enumerate(boxes):
        total = int(counts[ids].sum())
        weights = counts[ids]*values[ids, 3]
        alpha = int(weights.sum())
        if alpha:
            palette[i, :3] = (np.sum(values[ids, :3]*weights[:, None], axis=0)+alpha//2)//alpha
            palette[i, 3] = (alpha+total//2)//total
        else:
            palette[i] = values[ids[0]]
    pc = channels(palette[:len(boxes)].astype(np.int64))
    pg = groups(palette[:len(boxes)])
    mapped = np.empty(len(colors), dtype=np.uint8)
    for start in range(0, len(colors), 1024):
        delta = coords[start:start+1024, None, :] - pc[None, :, :]
        error = np.sum(delta*delta, axis=2)
        error[classes[start:start+1024, None] != pg[None, :]] = np.iinfo(np.int64).max
        mapped[start:start+1024] = error.argmin(axis=1)
    return palette.tobytes(), mapped[inverse].tobytes()
