#!/usr/bin/env python3
"""Turn the mockup harness's frames into the PNGs docs/guide.md shows.

    make -C tests mockup
    python3 tools/make-mockups.py

Reads tests/build/mockup/<scene>-<tv|drc>.bmp (written by tests/mockup_main.c)
and writes docs/mockups/<scene>-<tv|drc>.png. Standard library only, like
tools/gen_assets.py: the BMPs are SDL_SaveBMP's uncompressed 24- or 32-bit
output, which is all this reads.

The frames are drawn on a PC from invented data. They are mockups of what the
drawing code produces, not console captures, and the guide says so.
"""

import argparse
import os
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# The frames the guide uses. Anything else the harness writes stays local.
SCENES = [
    "first-run", "sign-in", "pairing", "qr-sign-in", "home", "spaces", "channels",
    "channel", "compose", "draft", "channel-error", "offtv-channel",
    "spaces-empty", "diagnostics", "channel-scrolled", "channel-media", "channel-files",
    "channel-forward", "viewer",
]


def shift_of(mask):
    if mask == 0:
        return 0, 0
    shift = 0
    while not (mask >> shift) & 1:
        shift += 1
    width = 0
    while (mask >> (shift + width)) & 1:
        width += 1
    return shift, width


def read_bmp(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"BM":
        raise ValueError(f"{path}: not a BMP")
    offset = struct.unpack_from("<I", data, 10)[0]
    header = struct.unpack_from("<I", data, 14)[0]
    width, height, _planes, bpp, compression = struct.unpack_from("<iiHHI", data, 18)
    if bpp not in (24, 32):
        raise ValueError(f"{path}: {bpp}-bit BMPs are not supported")
    if compression not in (0, 3):
        raise ValueError(f"{path}: compressed BMPs are not supported")
    if bpp == 32 and compression == 3 and header >= 52:
        masks = struct.unpack_from("<III", data, 54)
    else:
        masks = (0x00FF0000, 0x0000FF00, 0x000000FF)
    top_down = height < 0
    height = abs(height)
    stride = ((width * bpp + 31) // 32) * 4
    shifts = [shift_of(m) for m in masks]

    rows = []
    for y in range(height):
        src = y if top_down else height - 1 - y
        base = offset + src * stride
        row = bytearray()
        for x in range(width):
            if bpp == 24:
                b, g, r = data[base + 3 * x: base + 3 * x + 3]
                row += bytes((r, g, b))
            else:
                px = struct.unpack_from("<I", data, base + 4 * x)[0]
                for shift, bits in shifts:
                    v = (px >> shift) & ((1 << bits) - 1) if bits else 0
                    row.append(v * 255 // ((1 << bits) - 1) if bits and bits != 8 else v)
        rows.append(bytes(row))
    return width, height, rows


def write_png(path, width, height, rows):
    def chunk(kind, payload):
        body = kind + payload
        return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + row for row in rows)
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--frames", default=os.path.join(ROOT, "tests", "build", "mockup"))
    ap.add_argument("--out", default=os.path.join(ROOT, "docs", "mockups"))
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    missing = []
    for scene in SCENES:
        for surface in ("tv", "drc"):
            name = f"{scene}-{surface}"
            src = os.path.join(args.frames, name + ".bmp")
            if not os.path.exists(src):
                missing.append(name)
                continue
            w, h, rows = read_bmp(src)
            write_png(os.path.join(args.out, name + ".png"), w, h, rows)
            print(f"wrote docs/mockups/{name}.png ({w}x{h})")
    if missing:
        print("missing frames (run `make -C tests mockup` first): " + ", ".join(missing),
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
