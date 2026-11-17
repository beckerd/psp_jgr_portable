"""Lossless sign pages that keep adjacent material runs together.

An image may appear on more than one page. A global image-to-page cache can
otherwise force an already packed trim image to interrupt a later compatible
run, paying another texture bind and draw to save a few bytes of storage.
"""
import hashlib
import math
from PIL import Image


class SignAtlas:
    def __init__(self):
        self.pages = []

    @staticmethod
    def region(image):
        image = image.convert('RGBA')
        assert 0 < image.width <= 256 and 0 < image.height <= 256
        colors = set(image.getdata())
        assert len(colors) <= 256
        return image, (image.size, hashlib.sha256(image.tobytes()).digest()), colors

    @staticmethod
    def trial(page, regions):
        free, cached, colors, used = (list(page['free']), dict(page['cached']),
                                     set(page['colors']), list(page['used']))
        placements, copies = [], []
        for image, key, palette in regions:
            colors |= palette
            if len(colors) > 256:
                return None
            if key in cached:
                placements.append(cached[key])
                continue
            w, h = image.size
            choices = [(ww*hh-w*h, j) for j, (x, y, ww, hh) in enumerate(free)
                       if w <= ww and h <= hh]
            if not choices:
                return None
            _, j = min(choices)
            x, y, ww, hh = free.pop(j)
            if ww > w:
                free.append((x+w, y, ww-w, h))
            if hh > h:
                free.append((x, y+h, ww, hh-h))
            cached[key] = (x, y, w, h)
            placements.append(cached[key])
            copies.append((image, x, y))
            used[0], used[1] = max(used[0], x+w), max(used[1], y+h)
        return dict(free=free, cached=cached, colors=colors, used=used), placements, copies

    @staticmethod
    def empty():
        return dict(free=[(0, 0, 256, 256)], cached={}, colors=set(), used=[0, 0])

    def fits(self, images):
        return self.trial(self.empty(), [self.region(i) for i in images]) is not None

    def add_run(self, images):
        regions = [self.region(i) for i in images]
        assert self.trial(self.empty(), regions) is not None
        for page_id, page in enumerate(self.pages):
            result = self.trial(page, regions)
            if result is not None:
                break
        else:
            page_id = len(self.pages)
            # This deterministic padding color is never sampled by a panel.
            page = self.empty()
            page['image'] = Image.new('RGBA', (256, 256), min(regions[0][2]))
            self.pages.append(page)
            result = self.trial(page, regions)
        state, placements, copies = result
        page.update(state)
        for image, x, y in copies:
            page['image'].paste(image, (x, y))
        return [(page_id, *p) for p in placements]

    def finish(self):
        return [p['image'].crop((0, 0, max(16, 2**math.ceil(math.log2(p['used'][0]))),
                                 max(8, 2**math.ceil(math.log2(p['used'][1])))))
                for p in self.pages]
