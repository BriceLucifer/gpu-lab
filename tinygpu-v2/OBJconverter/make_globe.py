# /// script
# requires-python = ">=3.11"
# dependencies = ["pillow", "numpy"]
# ///
"""
make_globe.py: a textured globe for TinyGPU v2 (needs the 2047-triangle and palette mods).

  uv run make_globe.py <equirectangular image> <out.bin> [slices] [stacks]

Builds a latitude/longitude sphere (slices x stacks, single triangles at the poles), maps the
image onto it (u = longitude, v = latitude, north at the top), and writes a model file with a
16-colour palette chosen for the image plus a dithered 256x256 texture.
Image used for 3Dmodels/globe_*.bin: NASA Blue Marble (public domain), see 3Dmodels/source/.
"""
import math
import struct
import sys

import numpy as np
from PIL import Image

from palette_tool import choose_palette, dither, pack_texture, preview

R = 9.0   # radius in model units (TinyGPU models live in [-10, 10])


def sphere(slices, stacks):
    def vert(i, j):
        lat = math.pi / 2 - math.pi * j / stacks          # +90 .. -90
        lon = 2 * math.pi * i / slices
        p = (R * math.cos(lat) * math.cos(lon), R * math.sin(lat), R * math.cos(lat) * math.sin(lon))
        uv = (min(255, round(255 * i / slices)), 255 - min(255, round(255 * j / stacks)))   # GPU rows run south->north
        return p, uv

    tris = []
    for j in range(stacks):
        for i in range(slices):
            a, b = vert(i, j), vert(i + 1, j)
            c, d = vert(i + 1, j + 1), vert(i, j + 1)
            if j > 0:
                tris.append((a, b, c))
            if j < stacks - 1:
                tris.append((a, c, d))
    # outward winding: the normal cross(b-a, c-a) must point away from the centre
    out = []
    for a, b, c in tris:
        n = np.cross(np.subtract(b[0], a[0]), np.subtract(c[0], a[0]))
        centre = np.add(np.add(a[0], b[0]), c[0])
        out.append((a, b, c) if np.dot(n, centre) > 0 else (a, c, b))
    return out


def record(tri):
    """28 bytes, little endian, as OBJconverter writes a textured triangle."""
    (pa, ua), (pb, ub), (pc, uc) = tri
    q = lambda v: int(round(v * 256))
    b = b''.join(struct.pack('<h', q(c)) for p in (pa, pb, pc) for c in p)
    n = np.cross(np.subtract(pb, pa), np.subtract(pc, pa))
    n = n / (np.linalg.norm(n) or 1)
    nx, ny, nz = (q(c) & 0x3FF for c in n)
    b += struct.pack('<I', nz << 20 | ny << 10 | nx)
    b += bytes([ua[0], ua[1], ub[0], ub[1], uc[0], uc[1]])
    return b


def main():
    if len(sys.argv) < 3:
        print(__doc__); sys.exit(1)
    src, dst = sys.argv[1], sys.argv[2]
    slices = int(sys.argv[3]) if len(sys.argv) > 3 else 36
    stacks = int(sys.argv[4]) if len(sys.argv) > 4 else 20
    tris = sphere(slices, stacks)
    assert len(tris) <= 2047, len(tris)

    img = np.asarray(Image.open(src).convert("RGB").resize((256, 256), Image.LANCZOS), dtype=float)
    img = np.clip(255 * (img / 255) ** 0.75 * 1.1, 0, 255)   # brighter: the dark ocean lands on VGA blue
    # open ocean -> exactly VGA dark blue (0,0,85): flat, no dither dots; coasts keep their colour
    r, g, b = img[..., 0], img[..., 1], img[..., 2]
    ocean = (b > r + 25) & (b > g + 10) & (img.sum(-1) < 330)
    img[ocean] = (0, 0, 85)
    codes = choose_palette(img)
    idx = dither(img, codes, strength=0.6)
    pal = [0] + codes
    preview(dst.replace(".bin", "_preview.png"), idx, pal)

    out = bytearray(struct.pack('<H', len(tris)) + bytes([3]))   # textured + palette
    out += bytes(pal) + pack_texture(idx)
    for t in tris:
        out += record(t)
    open(dst, "wb").write(out)
    print(f"wrote {dst}: {len(tris)} triangles, palette", " ".join(f"{c:02x}" for c in pal))


if __name__ == "__main__":
    main()
