"""Procedural masks for the police HUD. See docs/THIRD_PARTY.md.

The last 35 cells of the final duty sheet hold white masks. A
quarter-circle with a separate stroke lets a card change size and tint
without stretching the radius or needing any additional DDS textures.
"""
import numpy as np
from PIL import Image, ImageDraw

SYMBOL_START = 109  # Absolute cell on the last 12 x 12 duty sheet.


def radio_symbols(store, x, y):
    """One shared mask per shape. The renderer animates their tint and opacity."""
    # The Radio header uses a 17-unit icon with the origin at its centre.
    dx, dy = (x - .5)*17, (y - .5)*17
    r = np.hypot(dx, dy)
    thick = 1.55/2
    cross = (np.abs(r - 5.7) <= thick) | (r <= 1.7)
    for a, b in [(dx, dy), (dy, dx)]:
        cross |= np.hypot(a, np.abs(b) - np.clip(np.abs(b), 4.2, 7.6)) <= thick
    store(109, cross*255)

    angle = np.clip(np.arctan2(dy, np.abs(dx)), -.77, .77)
    waves = r <= 1.7
    for radius in (4.3, 7.3):
        waves |= np.hypot(np.abs(dx)-radius*np.cos(angle), dy-radius*np.sin(angle)) <= thick
    store(110, waves*255)

    def star(radius, cy, ratio):
        image = Image.new("L", x.shape)
        unit = x.shape[0]/17
        a = np.arange(10)*np.pi/5
        radii = radius*np.where(np.arange(10)%2, ratio, 1)
        vertices = zip((8.5+radii*np.sin(a))*unit, (8.5+cy-radii*np.cos(a))*unit)
        ImageDraw.Draw(image).polygon(list(vertices), fill=255)
        return np.asarray(image)

    # Mirror the right side of the shield and its curved bottom edge.
    border = np.zeros_like(cross)
    def segment(x0, y0, x1, y1):
        u, v = x1-x0, y1-y0
        a, b = np.abs(dx)-x0, dy-y0
        t = np.clip((a*u+b*v)/(u*u+v*v), 0, 1)
        border[:] |= np.hypot(a-u*t, b-v*t) <= thick

    segment(0, -7.2, 6, -5.2)
    segment(6, -5.2, 6, -.4)
    prev = 6, -.4
    for t in np.linspace(0, 1, 17)[1:]:
        pt = (6*(1-t)**2 + 11.8*t*(1-t), -.4*(1-t)**2 + 8.4*t*(1-t) + 7.2*t*t)
        segment(*prev, *pt)
        prev = pt
    store(111, np.maximum(border*255, star(3.5, -.55, 1.6/3.5)))
    store(112, star(8.35, .64, .405))

    # Normalize to full alpha so a single opacity envelope drives each light.
    # Turn the top glow through 90 degrees for both sides. The centre
    # scanline also serves as the horizontal fade from each corner.
    glow = np.interp(np.hypot(2*x-1, y), [0, .26, .58, 1], [1, .39/.68, .13/.68, 0])*255
    store(113, glow.T)
    store(114, glow.T[:, ::-1])
    store(115, glow)
    store(116, np.interp(x, [0, .75, .87, 1], [0, 170/236, 1, 0])*255)


def draw_symbols(mask):
    assert mask.shape == (512, 512) and mask.dtype == np.uint8
    scale = 8
    size = 42 * scale

    def tile(index, samples):
        assert SYMBOL_START <= index < 144
        x, y = index % 12 * 42, index // 12 * 42
        assert not mask[y:y+42, x:x+42].any(), f'Cell {index} already in use'
        mask[y:y + 42, x:x + 42] = np.asarray(samples).reshape(
            42, scale, 42, scale).mean(axis=(1, 3)).round().astype(np.uint8)

    def store(index, samples):
        tile(120 + index, samples)

    y, x = (np.indices((size, size), dtype=float) + 0.5) / size
    radio_symbols(tile, x, y)
    radius = np.hypot(x - 1, y - 1)
    disk = radius < 1
    ring = disk & (radius >= 14/16)
    angle = np.arctan2(1-y, 1-x) * 15
    for i, region in enumerate([disk, ring, ring & ((angle + 1) % 10 < 6)]):
        for k in range(4):
            store(4*i + k, np.rot90(region, -k) * 255)
    store(12, (x*4 % 1 < 0.60) * 255)
    store(13, (y*4 % 1 < 0.60) * 255)

    for index in range(-3, 24):
        if 0 <= index < 14:
            continue
        icon = Image.new("L", (size, size))
        pen = ImageDraw.Draw(icon)
        unit = size / 18

        def points(*coords):
            return tuple(round(p * unit) for p in coords)

        def line(*coords, width=1.65):
            pen.line(points(*coords), fill=255, width=round(width*unit), joint="curve")

        def dot(cx, cy, r, fill=255):
            pen.ellipse(points(cx-r, cy-r, cx+r, cy+r), fill)

        if index == -3:
            line(1, 9, 16, 9)
            line(10, 3, 16, 9, 10, 15)
        elif index == -2:
            pen.polygon(points(9, 2, 17, 16, 1, 16), fill=255)
        elif index == -1:
            pen.ellipse(points(2, 2, 16, 16), outline=255, width=round(unit*1.5))
            pen.pieslice(points(2, 2, 16, 16), -90, 0, fill=255)
        elif index in (14, 15):
            for sign in (-1, 1):
                arc = [(1.5+15*t, 9+sign*13.6*t*(1-t)) for t in np.linspace(0, 1, 40)]
                line(*(p for pair in arc for p in pair))
            dot(9, 9, 3)
            if index == 15:
                dot(9, 9, 1.45, 0)
                line(2.5, 15.5, 15.5, 2.5, width=2)
        elif index == 16:
            line(9, 2, 16, 9, 9, 16, 2, 9, 9, 2)
            dot(9, 9, 1.8)
        elif index == 17:
            for a, b in ((-135, 81), (117, 198)):
                pen.arc(points(2.8, 2.8, 15.2, 15.2), a, b, 255, round(unit*1.75))
            dot(9, 9, 2)
        elif index == 18:
            line(2, 14, 2, 9, 4, 4.5, 14, 4.5, 16, 9, 16, 14, 2, 14)
            line(2, 9, 16, 9)
            for cx in (4, 14):
                dot(cx, 11.6, 1)
                line(cx, 14, cx, 16, width=2.5)
        elif index == 19:
            dot(9, 7, 6)
            pen.polygon(points(3.9, 10, 9, 17, 14.1, 10), fill=255)
            dot(9, 7, 2.3, 0)
        elif index == 20:
            for sx in (2, 10):
                line(sx, 6, sx, 2, sx+6, 2)
                line(sx, 12, sx, 16, sx+6, 16)
            dot(9, 7, 3)
            pen.arc(points(4.2, 10, 13.8, 17), 180, 360, 255, round(unit*1.7))
        elif index == 21:
            pen.arc(points(2.5, 2, 15.5, 15), 180, 360, 255, round(unit*1.8))
            for sx in (2, 13.5):
                pen.rectangle(points(sx, 8, sx+2.5, 13.5), fill=255)
            line(14, 13.5, 11, 16, 8, 16)
        elif index == 22:
            pen.rectangle(points(4, 6.5, 14, 16), outline=255, width=round(unit*1.8))
            line(6, 7, 6, 2)
            line(7, 10, 11, 10)
            dot(8, 13, 0.8)
        else:
            line(2, 4.5, 16, 4.5)
            line(9, 2, 9, 13)
            line(3, 16, 9, 13, 15, 16)
        store(index, icon)
