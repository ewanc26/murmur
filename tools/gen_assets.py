#!/usr/bin/env python3
"""Generate Murmur's artwork: the icon, the TV and DRC splash screens, and docs/logo.svg.

Murmur's own mark is a starling murmuration: the figure-of-eight flock the
band draws across every screen (ui/render.c build_band), on the dusk ramp
(ui/theme.c), with the amber horizon line under it. The icon, both splashes and
the README logo draw that same flock, so the console and the README carry one
mark.

The artwork is procedural rather than checked in as binaries, so the palette
stays in one place and can be regenerated after a design change. Pure stdlib
on purpose: the Wii U toolchain box is not guaranteed to have Pillow or
ImageMagick available.

    python3 tools/gen_assets.py

Sizes are dictated by wuhbtool: 128x128 icon, 1280x720 TV splash, 854x480 DRC
splash.
"""

import math
import os
import struct
import zlib

ASSETS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets")
DOCS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "docs")

ICON_SIZE = 128
TV_SIZE = (1280, 720)
DRC_SIZE = (854, 480)

# The dusk palette, the same values as src/ui/theme.c.
BG_TOP = (0x19, 0x17, 0x33)      # night indigo
BG_BOTTOM = (0x2D, 0x1E, 0x3B)   # warming to plum
TEXT = (0xF3, 0xEE, 0xF8)        # the flock
ACCENT = (0xFF, 0xB0, 0x4A)      # sunset amber: the horizon

HORIZON = 0.76                   # the horizon sits this far down, as a fraction of height

class Image:
    def __init__(self, width, height, fill=(0, 0, 0)):
        self.width = width
        self.height = height
        self.pixels = [[fill for _ in range(width)] for _ in range(height)]

    def put(self, x, y, colour, alpha=1.0):
        if 0 <= x < self.width and 0 <= y < self.height and alpha > 0.0:
            self.pixels[y][x] = blend(self.pixels[y][x], colour, alpha)

    def write_png(self, path):
        raw = bytearray()
        for row in self.pixels:
            raw.append(0)  # filter type 0 (None)
            for r, g, b in row:
                raw += bytes((r, g, b))

        def chunk(tag, data):
            out = struct.pack(">I", len(data)) + tag + data
            return out + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

        header = struct.pack(">IIBBBBB", self.width, self.height, 8, 2, 0, 0, 0)
        png = b"\x89PNG\r\n\x1a\n"
        png += chunk(b"IHDR", header)
        png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        png += chunk(b"IEND", b"")

        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as handle:
            handle.write(png)
        print("wrote %s (%dx%d, %d bytes)" % (path, self.width, self.height, len(png)))


def lerp(a, b, t):
    return a + (b - a) * t


def mix(c1, c2, t):
    return tuple(int(round(lerp(c1[i], c2[i], t))) for i in range(3))


def blend(dst, src, alpha):
    """Composite src over dst with the given 0..1 coverage."""
    alpha = max(0.0, min(1.0, alpha))
    return tuple(int(round(lerp(dst[i], src[i], alpha))) for i in range(3))


def vertical_gradient(image, top, bottom):
    for y in range(image.height):
        colour = mix(top, bottom, y / max(1, image.height - 1))
        for x in range(image.width):
            image.pixels[y][x] = colour


# --- The murmuration -------------------------------------------------------
#
# The same figure-of-eight as the band (ui/render.c build_band): a fixed pattern
# from the same LCG, so every surface draws the same birds. Each bird is a
# chevron, two strokes meeting at the front.

LCG_SEED = 0x5EEDB1D5
BIRDS = 46


def flock_birds():
    """Yields (u, v, depth) in 0..1 across the flock's bounding box.

    u and v are relative to the centre, in units of the flock's half-width;
    depth in 0..1 is how far the bird sits from the flock's line (1 = on it).
    """
    seed = LCG_SEED
    for _ in range(BIRDS):
        seed = (seed * 1664525 + 1013904223) & 0xFFFFFFFF
        t = (seed >> 8) / float(1 << 24) * 2.0 * math.pi
        seed = (seed * 1664525 + 1013904223) & 0xFFFFFFFF
        spread = (seed >> 8) / float(1 << 24)
        seed = (seed * 1664525 + 1013904223) & 0xFFFFFFFF
        jitter = (seed >> 8) / float(1 << 24) - 0.5
        k = 0.55 + 0.45 * spread
        u = math.sin(t) * k + jitter * 0.12
        v = math.sin(t) * math.cos(t) * k * 2.0 * 0.5 + jitter * 0.18
        yield u, v, 1.0 - spread


def draw_chevron(image, cx, cy, span, colour, alpha, thick):
    """One bird: two strokes from the wing tips to the front, antialiased."""
    half = span / 2.0
    tips = [(cx - half, cy + span * 0.28), (cx, cy - span * 0.22), (cx + half, cy + span * 0.28)]
    segments = [(tips[0], tips[1]), (tips[1], tips[2])]
    x0 = max(0, int(cx - half - thick) - 1)
    x1 = min(image.width, int(cx + half + thick) + 2)
    y0 = max(0, int(cy - span * 0.22 - thick) - 1)
    y1 = min(image.height, int(cy + span * 0.28 + thick) + 2)
    for y in range(y0, y1):
        py = y + 0.5
        for x in range(x0, x1):
            px = x + 0.5
            best = None
            for (ax, ay), (bx, by) in segments:
                dx, dy = bx - ax, by - ay
                t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)
                t = max(0.0, min(1.0, t))
                d = math.hypot(px - (ax + t * dx), py - (ay + t * dy))
                best = d if best is None else min(best, d)
            cover = thick / 2.0 - best + 0.5
            if cover > 0.0:
                image.put(x, y, colour, alpha * min(1.0, cover))


def draw_flock(image, cx, cy, half_width, colour=TEXT, bird_span=None):
    """The murmuration centred on (cx, cy). `half_width` is the flock's half-width in pixels."""
    span = bird_span if bird_span is not None else half_width * 0.17
    thick = max(1.2, span * 0.22)
    for u, v, depth in flock_birds():
        x = cx + u * half_width
        y = cy + v * half_width * 0.62
        alpha = 0.45 + 0.55 * depth
        draw_chevron(image, x, y, span, colour, alpha, thick)


def draw_horizon(image, y, thick):
    """The amber line under the flock, fading out towards both edges."""
    y0 = int(round(y - thick / 2.0))
    for row in range(max(0, y0), min(image.height, y0 + max(1, int(round(thick))))):
        for x in range(image.width):
            edge = min(x, image.width - 1 - x) / float(image.width * 0.18)
            image.put(x, row, ACCENT, min(1.0, edge))


def make_icon():
    size = ICON_SIZE
    image = Image(size, size, BG_TOP)
    # Full-bleed square: the Wii U menu rounds icons itself, so pre-rounded
    # corners show up as dark wedges.
    vertical_gradient(image, BG_TOP, BG_BOTTOM)
    cx = size / 2.0
    draw_flock(image, cx, size * 0.42, size * 0.46)
    draw_horizon(image, size * HORIZON, 2.0)
    image.write_png(os.path.join(ASSETS, "icon.png"))


def make_splash(width, height, path, mark_scale):
    image = Image(width, height, BG_TOP)
    vertical_gradient(image, BG_TOP, BG_BOTTOM)
    half = min(width, height) * mark_scale
    draw_flock(image, width / 2.0, height * 0.44, half)
    draw_horizon(image, height * HORIZON, max(2.0, height / 240.0))
    image.write_png(path)


# The logo follows docs/house-style.md: a silhouette of <rect> cells on a 3 by 5
# grid, one `.logo` fill class in the two house greens. So the flock is
# rasterised onto that grid, one bird per chevron, and the horizon is left out
# (it would need a second colour).
LOGO_CELL_W = 3
LOGO_CELL_H = 5
LOGO_COLS = 98          # 294 units wide
LOGO_ROWS = 28          # 140 units tall


def logo_grid():
    """LOGO_ROWS x LOGO_COLS booleans: True where a bird covers the cell centre."""
    grid = [[False] * LOGO_COLS for _ in range(LOGO_ROWS)]
    cx, cy = LOGO_COLS / 2.0, LOGO_ROWS / 2.0
    half = LOGO_COLS * 0.40
    span = half * 0.17
    thick = 1.5
    for u, v, _depth in flock_birds():
        bx = cx + u * half
        by = cy + v * half * 0.45
        tips = [(bx - span / 2.0, by + span * 0.28), (bx, by - span * 0.22),
                (bx + span / 2.0, by + span * 0.28)]
        for (ax, ay), (qx, qy) in [(tips[0], tips[1]), (tips[1], tips[2])]:
            for row in range(max(0, int(min(ay, qy) - thick) - 1),
                             min(LOGO_ROWS, int(max(ay, qy) + thick) + 2)):
                for col in range(max(0, int(min(ax, qx) - thick) - 1),
                                 min(LOGO_COLS, int(max(ax, qx) + thick) + 2)):
                    px, py = col + 0.5, row + 0.5
                    dx, dy = qx - ax, qy - ay
                    t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)))
                    if math.hypot(px - (ax + t * dx), py - (ay + t * dy)) <= thick / 2.0:
                        grid[row][col] = True
    return grid


def write_logo_svg(path):
    grid = logo_grid()
    rects = []
    for row, cells in enumerate(grid):
        col = 0
        while col < LOGO_COLS:
            if cells[col]:
                start = col
                while col < LOGO_COLS and cells[col]:
                    col += 1
                rects.append('<rect x="%d" y="%d" width="%d" height="%d"/>' % (
                    start * LOGO_CELL_W, row * LOGO_CELL_H,
                    (col - start) * LOGO_CELL_W, LOGO_CELL_H))
            else:
                col += 1
    svg = (
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" role="img" '
        'aria-label="Murmur logo"><style>@media (prefers-color-scheme: dark) '
        '{ .logo { fill: #4ade80; } } @media (prefers-color-scheme: light), '
        '(prefers-color-scheme: no-preference) { .logo { fill: #15803d; } }</style>'
        '<g class="logo" shape-rendering="crispEdges">%s</g></svg>'
    ) % (LOGO_COLS * LOGO_CELL_W, LOGO_ROWS * LOGO_CELL_H, "".join(rects))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as handle:
        handle.write(svg)
    print("wrote %s (%d rects)" % (path, len(rects)))


def main():
    os.makedirs(ASSETS, exist_ok=True)
    write_logo_svg(os.path.join(DOCS, "logo.svg"))
    make_icon()
    make_splash(TV_SIZE[0], TV_SIZE[1], os.path.join(ASSETS, "tv_splash.png"), 0.22)
    make_splash(DRC_SIZE[0], DRC_SIZE[1], os.path.join(ASSETS, "drc_splash.png"), 0.24)


if __name__ == "__main__":
    main()
