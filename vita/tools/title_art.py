#!/usr/bin/env python3
"""Draws vita/title's pictures: original art, nothing from the game. Needs numpy, Pillow, cairocffi and the free font
Lilita One (OFL) installed.  title_art.py <output folder>

The LiveArea page (840x500): the Start box covers about 272-568 x 118-296, three buttons hang from the top at 290-560 and
the page's corner peels at the top right, so the name goes below the box. The Start button covers startup.png's lower 40."""
import math
import random
import sys

import cairocffi as cairo
import numpy as np
from PIL import Image

FONT = "Lilita One"


def mix(a, b, t):
    return a + (b - a) * t[..., None]


def smooth(lo, hi, x):
    t = np.clip((x - lo) / (hi - lo), 0, 1)
    return t * t * (3 - 2 * t)


def sky(w, h, cx, cy, scale, seed=3):
    """The vortex: arms of light winding into a bright core, over a night sky that warms towards the ground."""
    s = 2
    y, x = np.mgrid[0:h * s, 0:w * s].astype(np.float32) / s
    dx, dy = (x - cx) / scale, (y - cy) / scale * 1.45
    r = np.sqrt(dx * dx + dy * dy) + 1e-4
    a = np.arctan2(dy, dx)
    lr = np.log(r)
    wob = 0.35 * np.sin(3 * a + 2.0 * lr) + 0.2 * np.sin(5 * a - 3.1 * lr + 1)
    arms = 0.5 + 0.5 * np.sin(3 * a + 5.2 * lr + wob)
    fine = 0.5 + 0.5 * np.sin(11 * a + 17 * lr + 2 * wob)
    c = lambda *v: np.array(v, np.float32)
    img = mix(c(10, 12, 44), c(34, 22, 92), smooth(0, h, y))
    img = mix(img, c(190, 58, 96), 0.75 * smooth(h * 0.55, h * 1.05, y))
    img = mix(img, c(255, 150, 60), 0.6 * smooth(h * 0.8, h * 1.1, y))
    fade = np.exp(-(r / 1.15) ** 2)
    img = mix(img, c(24, 170, 190), fade * smooth(0.45, 1, arms) * 0.85)
    img = mix(img, c(120, 245, 225), fade * smooth(0.78, 1, arms) * (0.35 + 0.5 * fine))
    img = mix(img, c(14, 10, 50), np.exp(-(r / 1.0) ** 2) * smooth(0.55, 1, 1 - arms) * 0.6)
    img = mix(img, c(255, 214, 120), np.exp(-(r / 0.42) ** 2) * 0.85)
    img = mix(img, c(255, 250, 228), np.exp(-(r / 0.22) ** 2))
    img = img.reshape(h, s, w, s, 3).mean((1, 3))
    rng = random.Random(seed)
    for _ in range(w * h // 3200):
        px, py = rng.randrange(1, w - 1), rng.randrange(1, int(h * 0.7))
        if math.hypot((px - cx) / scale, (py - cy) / scale * 1.45) > 0.75:
            v = rng.uniform(60, 190)
            img[py, px] = np.minimum(255, img[py, px] + v)
            if v > 150:
                for ox, oy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    img[py + oy, px + ox] = np.minimum(255, img[py + oy, px + ox] + v * 0.35)
    return img


def surface(img):
    h, w = img.shape[:2]
    buf = np.zeros((h, w, 4), np.uint8)
    buf[..., 0], buf[..., 1], buf[..., 2], buf[..., 3] = img[..., 2], img[..., 1], img[..., 0], 255
    data = bytearray(buf.tobytes())
    return cairo.ImageSurface.create_for_data(data, cairo.FORMAT_RGB24, w, h, w * 4), data


def rgb(hexa, alpha=1.0):
    return tuple(int(hexa[i:i + 2], 16) / 255 for i in (0, 2, 4)) + (alpha,)


def leaf(g, x, y, angle, size, bend):
    """A palm frond: a bowed rib with its leaflets as notches."""
    g.save()
    g.translate(x, y)
    g.rotate(angle)
    n, top, low = 13, [], []
    for i in range(n + 1):
        t = i / n
        px, py = size * t, bend * size * t * t
        wide = size * 0.2 * math.sin(math.pi * min(1, t * 0.93 + 0.07)) ** 0.7
        top += [(px, py - wide * 0.35), (px + size * 0.035, py - wide)]
        low += [(px, py + wide * 0.35), (px + size * 0.035, py + wide)]
    g.move_to(0, 0)
    for p in top:
        g.line_to(*p)
    g.line_to(size * 1.06, bend * size * 1.12)
    for p in reversed(low):
        g.line_to(*p)
    g.close_path()
    g.fill()
    g.restore()


def palm(g, x, y, height, lean, size):
    tx, ty = x + lean, y - height
    g.move_to(x - size * 0.09, y)
    g.curve_to(x + lean * 0.1, y - height * 0.5, tx - lean * 0.2, ty + height * 0.2, tx - size * 0.03, ty)
    g.line_to(tx + size * 0.05, ty)
    g.curve_to(tx - lean * 0.1, ty + height * 0.2, x + lean * 0.3 + size * 0.1, y - height * 0.5, x + size * 0.12, y)
    g.close_path()
    g.fill()
    for a, s, b in ((-2.9, 1, -0.5), (-2.35, 0.95, -0.42), (-1.75, 0.8, -0.2), (-1.2, 0.85, 0.3), (-0.65, 0.95, 0.42),
                    (-0.15, 1, 0.5), (0.35, 0.8, 0.45), (2.8, 0.8, -0.45)):
        leaf(g, tx, ty, a, size * s, b)


def jungle(g, w, h, unit, sides=True):
    rng = random.Random(8)
    for colour, base, amp in (("3a1a5c", 0.80, 0.035), ("23104a", 0.865, 0.03), ("10082c", 0.94, 0.025)):
        g.set_source_rgba(*rgb(colour))
        g.move_to(0, h)
        x = 0.0
        g.line_to(0, h * base)
        while x < w:
            step = unit * rng.uniform(0.35, 0.8)
            y = h * (base + rng.uniform(-amp, amp) + 0.05 * math.sin(math.pi * min(1, (x + step) / w)))
            g.curve_to(x + step * 0.15, y - unit * 0.3, x + step * 0.85, y - unit * 0.3, x + step, y)
            x += step
        g.line_to(w, h)
        g.close_path()
        g.fill()
    if sides:
        g.set_source_rgba(*rgb("10082c"))
        palm(g, w * 0.055, h * 1.02, h * 0.60, w * 0.035, unit * 1.45)
        palm(g, w * 0.95, h * 1.02, h * 0.50, -w * 0.03, unit * 1.3)
        palm(g, w * 0.16, h * 1.02, h * 0.34, -w * 0.02, unit * 0.95)
        palm(g, w * 0.855, h * 1.02, h * 0.29, w * 0.02, unit * 0.85)


def crate(g, x, y, size, angle):
    """A plain wooden box tumbling into the vortex, lit from its core."""
    g.save()
    g.translate(x, y)
    g.rotate(angle)
    g.scale(size / 2, size / 2)

    def quad(points, colour, edge=True):
        g.move_to(*points[0])
        for p in points[1:]:
            g.line_to(*p)
        g.close_path()
        g.set_source_rgba(*rgb(colour))
        g.fill_preserve()
        g.set_source_rgba(*rgb("2a1020"))
        g.set_line_width(0.09 if edge else 0.05)
        g.set_line_join(cairo.LINE_JOIN_ROUND)
        g.stroke()

    a, b, c, d = (-1, -0.55), (0.45, -0.6), (0.5, 0.95), (-0.95, 1)
    e, f, k = (-0.45, -1.1), (0.98, -1.12), (1.0, 0.42)
    quad((a, e, f, b), "ffcf7a")
    quad((b, f, k, c), "8a4326")
    quad((a, b, c, d), "c87434")
    for t in (0.27, 0.5, 0.73):
        g.move_to(-1 + 0.05 * t, -0.55 + 1.55 * t)
        g.line_to(0.45 + 0.05 * t, -0.6 + 1.55 * t)
        g.set_line_width(0.05)
        g.stroke()
    g.set_source_rgba(*rgb("ffcf7a", 0.95))
    quad(((-0.98, -0.32), (-0.72, -0.56), (0.49, 0.72), (0.24, 0.96)), "e89a4a")
    g.set_source_rgba(*rgb("2a1020"))
    g.set_line_width(0.09)
    for p in ((a, b, c, d),):
        g.move_to(*p[0])
        for q in p[1:]:
            g.line_to(*q)
        g.close_path()
        g.stroke()
    g.restore()


def name(g, cx, base, size, text, arc=0.0):
    """Letters along a slight arc: a deep shadow, a thick outline, a warm fill with a light upper edge."""
    g.select_font_face(FONT)
    g.set_font_size(size)
    total = g.text_extents(text)[4]
    x = cx - total / 2
    placed = []
    for ch in text:
        adv = g.text_extents(ch)[4]
        u = (x + adv / 2 - cx) / (total / 2)
        placed.append((ch, x + adv / 2, base + arc * size * u * u, adv, u * arc * 2 * size / (total / 2)))
        x += adv

    def each(draw):
        for ch, px, py, adv, turn in placed:
            g.save()
            g.translate(px, py)
            g.rotate(turn)
            g.move_to(-adv / 2, 0)
            g.text_path(ch)
            draw()
            g.new_path()
            g.restore()

    def stroke(colour, width):
        g.set_line_join(cairo.LINE_JOIN_ROUND)

        def draw():
            g.set_source_rgba(*rgb(colour))
            g.set_line_width(width)
            g.stroke()
        return draw

    g.save()
    g.translate(0, size * 0.075)
    each(stroke("0a0524", size * 0.26))
    g.restore()
    each(stroke("0a0524", size * 0.24))
    each(stroke("fff3d0", size * 0.10))

    def fill():
        p = cairo.LinearGradient(0, -size * 0.74, 0, size * 0.04)
        for at, colour in ((0, "ffe14a"), (0.5, "ffab22"), (0.52, "ff8a14"), (1, "e8431c")):
            p.add_color_stop_rgba(at, *rgb(colour))
        g.set_source(p)
        g.fill()
    each(fill)


def save(data, w, h, path):
    a = np.frombuffer(bytes(data), np.uint8).reshape(h, w, 4)[..., 2::-1]
    im = Image.fromarray(a.copy(), "RGB")
    colours = im.quantize(256, method=Image.Quantize.MEDIANCUT, kmeans=3)
    im = im.quantize(palette=colours, dither=Image.Dither.FLOYDSTEINBERG)
    im.putpalette((im.getpalette() + [0] * 768)[:768])  # the Vita wants whole palettes
    im.save(path)
    print(path, im.size, im.mode, len(im.getcolors()))


def page(out):
    w, h = 840, 500
    s, d = surface(sky(w, h, 420, 206, 330))
    g = cairo.Context(s)
    jungle(g, w, h, 90)
    for c in ((150, 120, 58, -0.35), (690, 205, 66, 0.4), (222, 262, 36, 0.7), (622, 92, 30, -0.6)):
        crate(g, *c)
    name(g, 420, 398, 104, "CrashWOC", 0.0)
    name(g, 420, 462, 52, "Vita")
    s.finish()
    save(d, w, h, out + "/bg0.png")


def gate(out):
    w, h = 280, 158
    s, d = surface(sky(w, h, 140, 62, 120, 5))
    g = cairo.Context(s)
    jungle(g, w, h, 40)
    crate(g, 140, 60, 56, -0.22)
    crate(g, 62, 42, 20, 0.5)
    crate(g, 222, 74, 24, -0.6)
    s.finish()
    save(d, w, h, out + "/startup.png")


def icon(out):
    k = 4
    w = h = 128
    s, d = surface(sky(w * k, h * k, 64 * k, 58 * k, 62 * k, 6))
    g = cairo.Context(s)
    g.scale(k, k)
    crate(g, 64, 45, 50, -0.2)
    name(g, 64, 100, 33, "WOC")
    s.finish()
    a = np.frombuffer(bytes(d), np.uint8).reshape(h * k, w * k, 4)
    a = a.reshape(h, k, w, k, 4).mean((1, 3)).round().astype(np.uint8)
    save(a.tobytes(), w, h, out + "/icon0.png")


def splash(out):
    w, h = 960, 544
    s, d = surface(sky(w, h, 480, 215, 390))
    g = cairo.Context(s)
    jungle(g, w, h, 100)
    for c in ((480, 170, 120, -0.2), (205, 135, 62, -0.5), (745, 225, 74, 0.4), (290, 285, 36, 0.8), (672, 88, 34, -0.6)):
        crate(g, *c)
    name(g, 480, 390, 140, "CrashWOC")
    name(g, 480, 474, 68, "Vita")
    s.finish()
    save(d, w, h, out + "/pic0.png")


if __name__ == "__main__":
    for draw in (page, gate, icon, splash):
        draw(sys.argv[1])
