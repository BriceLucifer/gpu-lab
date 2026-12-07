# /// script
# requires-python = ">=3.11"
# dependencies = ["pillow", "numpy"]
# ///
"""
palette_tool.py — add a 16-color palette to a TinyGPU v2 model file (MOD palette).

Run with uv (it builds an isolated env with Pillow + NumPy, nothing is installed globally):

  uv run palette_tool.py flat    <in.bin> <out.bin> <r,g,b>          # 15-level shading ramp of one color
  uv run palette_tool.py tex     <in.bin> <out.bin> <image|jupiter>  # adaptive 15-color texture + dithering
  uv run palette_tool.py fixed   <in.bin> <out.bin> <image|jupiter>  # same texture, original fixed RGB121 way
  uv run palette_tool.py jupiter <out.png>                           # just save the procedural texture

Model file layout (flash):
  byte 0-1  triangle count, little endian
  byte 2    bit0 = has texture, bit1 = has palette (MOD)
  [16 bytes palette, only when bit1]  each byte = 00RRGGBB (2 bits per channel, the VGA PMOD's 64 colors)
  [32768 bytes texture, only when bit0]  256x256, 4 bits per texel
  triangles: 22 bytes each (flat) or 28 bytes each (textured)

Palette index 0 is the background (the back buffer is cleared to 0), so models use indices 1-15.
"""
import sys

import numpy as np
from PIL import Image

LEVELS = np.array([0, 85, 170, 255])  # what each 2-bit DAC value looks like on screen


# ---------------------------------------------------------------- model file
def read_model(path):
    b = open(path, "rb").read()
    numtri = b[0] | b[1] << 8
    flags = b[2]
    pos = 3
    if flags & 2:
        pos += 16  # skip an existing palette
    tex = None
    if flags & 1:
        tex = b[pos:pos + 32768]
        pos += 32768
    tris = b[pos:]
    per = 28 if flags & 1 else 22
    assert len(tris) >= numtri * per, f"file too short: {len(tris)} < {numtri}*{per}"
    return numtri, tex, tris[:numtri * per]


def write_model(path, numtri, tris, tex=None, pal=None):
    flags = (1 if tex is not None else 0) | (2 if pal is not None else 0)
    out = bytearray([numtri & 0xFF, numtri >> 8, flags])
    if pal is not None:
        out += bytes(pal)
    if tex is not None:
        out += tex
    out += tris
    open(path, "wb").write(out)
    print(f"wrote {path}: {numtri} triangles, texture={tex is not None}, palette={pal is not None}")


# ---------------------------------------------------------------- colors
def all_vga_colors():
    """The 64 colors the TinyVGA PMOD can show: (code 00RRGGBB, rgb 0-255)."""
    codes, rgbs = [], []
    for r in range(4):
        for g in range(4):
            for b in range(4):
                codes.append(r << 4 | g << 2 | b)
                rgbs.append((LEVELS[r], LEVELS[g], LEVELS[b]))
    return np.array(codes), np.array(rgbs, dtype=float)


VGA_CODES, VGA_RGB = all_vga_colors()


def snap(rgb):
    """Nearest of the 64 VGA colors (weighted RGB distance, green counts most)."""
    w = np.array([0.30, 0.59, 0.11])
    d = (((VGA_RGB - np.asarray(rgb, dtype=float)) ** 2) * w).sum(axis=1)
    i = int(d.argmin())
    return int(VGA_CODES[i]), VGA_RGB[i]


def code_to_rgb(code):
    return np.array([LEVELS[code >> 4 & 3], LEVELS[code >> 2 & 3], LEVELS[code & 3]], dtype=float)


# ---------------------------------------------------------------- texture packing
def pack_texture(idx):
    """256x256 array of 4-bit indices -> 32768 bytes, in the order the GPU fetches them.
    Same order as img2binhex_tex.py: for each group of 4 texels (x..x+3) the bytes are
    (t[x+3]<<4 | t[x+2]) then (t[x+1]<<4 | t[x])."""
    out = bytearray()
    for y in range(256):
        row = idx[y]
        for x in range(0, 256, 4):
            out.append(int(row[x + 3]) << 4 | int(row[x + 2]))
            out.append(int(row[x + 1]) << 4 | int(row[x]))
    return bytes(out)


# ---------------------------------------------------------------- images
def jupiter():
    """A procedural Jupiter-like texture, 256x256, wraps left-right for a sphere."""
    rng = np.random.default_rng(7)
    H = W = 256

    def noise(scale):
        # smooth value noise that wraps horizontally
        gw, gh = W // scale, H // scale + 2
        g = rng.random((gh, gw))
        ys, xs = np.mgrid[0:H, 0:W] / scale
        x0, y0 = xs.astype(int), ys.astype(int)
        fx, fy = xs - x0, ys - y0
        fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        a = g[y0, x0 % gw]; b = g[y0, (x0 + 1) % gw]
        c = g[y0 + 1, x0 % gw]; d = g[y0 + 1, (x0 + 1) % gw]
        return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

    turb = 0.5 * noise(32) + 0.3 * noise(16) + 0.2 * noise(8)
    lat = np.mgrid[0:H, 0:W][0] / H
    band = lat * 9 + 0.9 * (turb - 0.5)
    stops = np.array([[245, 238, 220], [215, 180, 135], [170, 110, 70], [230, 205, 165],
                      [140, 85, 55], [235, 220, 195], [195, 140, 95]], dtype=float)
    t = band % len(stops)
    i0 = t.astype(int)
    f = (t - i0)[..., None]
    img = stops[i0] * (1 - f) + stops[(i0 + 1) % len(stops)] * f
    # Great Red Spot
    ys, xs = np.mgrid[0:H, 0:W]
    e = ((xs - 170) / 26.0) ** 2 + ((ys - 165) / 13.0) ** 2
    spot = np.clip(1.3 - e, 0, 1)[..., None]
    img = img * (1 - spot) + np.array([190, 75, 45]) * spot
    return np.clip(img, 0, 255)


def load_image(arg):
    if arg == "jupiter":
        return jupiter()
    im = Image.open(arg).convert("RGB").resize((256, 256), Image.LANCZOS)
    return np.asarray(im, dtype=float)


# ---------------------------------------------------------------- palette selection
def choose_palette(img, k=15):
    """Greedy pick from the 64 VGA colors: each step adds the color that lowers the
    image's total error (distance of each pixel to its nearest chosen color) the most.
    Returns k distinct VGA codes."""
    px = img.reshape(-1, 3)
    sample = px[np.random.default_rng(1).choice(len(px), 8192, replace=False)]
    d_all = ((sample[:, None, :] - VGA_RGB[None]) ** 2).sum(-1)   # 8192 x 64
    best = np.full(len(sample), np.inf)
    chosen = []
    for _ in range(k):
        cost = np.minimum(best[:, None], d_all).sum(0)              # total error if we add each color
        cost[chosen] = np.inf
        j = int(cost.argmin())
        if cost[j] >= best.sum():                                   # no color helps any more
            break
        chosen.append(j)
        best = np.minimum(best, d_all[:, j])
    codes = [int(VGA_CODES[j]) for j in chosen]
    return codes + [codes[-1]] * (k - len(codes))                   # pad unused slots


def dither(img, pal_codes, strength=1.0):
    """Floyd-Steinberg dithering to the palette. Returns 256x256 indices 1..15.
    strength < 1 spreads less of the error: calmer flat areas, a bit more banding."""
    pal_rgb = np.array([code_to_rgb(c) for c in pal_codes])
    work = img.copy()
    out = np.zeros((256, 256), dtype=np.uint8)
    for y in range(256):
        for x in range(256):
            old = work[y, x]
            j = int(((pal_rgb - old) ** 2).sum(1).argmin())
            out[y, x] = j + 1
            err = (old - pal_rgb[j]) * strength
            if x + 1 < 256: work[y, x + 1] += err * 7 / 16
            if y + 1 < 256:
                if x > 0: work[y + 1, x - 1] += err * 3 / 16
                work[y + 1, x] += err * 5 / 16
                if x + 1 < 256: work[y + 1, x + 1] += err * 1 / 16
    return out


def fixed_rgb121(img):
    """The original tool's mapping: R 1 bit, G 2 bits, B 1 bit, no dithering."""
    r = (img[..., 0] // 128).astype(int)
    g = (img[..., 1] // 64).astype(int)
    b = (img[..., 2] // 128).astype(int)
    return (r << 3 | g << 1 | b).astype(np.uint8)


def shading_ramp(base, background=(0, 0, 0)):
    """pal[0] = background, pal[1..15] = dark -> base color -> highlight.
    The 2-bit DAC has few colors near any one hue, so instead of snapping 15 targets
    (many land on the same color) we collect every VGA color close to the curve
    dark -> base -> toward white, order them along the curve, and spread 15 levels over them."""
    base = np.array(base, dtype=float)
    pts = [base * 0.12, base, base + (255 - base) * 0.6]           # the curve, as 2 segments
    def along(c):
        best = (1e9, 0.0)
        for i in range(2):
            a, b = pts[i], pts[i + 1]
            t = float(np.clip(np.dot(c - a, b - a) / np.dot(b - a, b - a), 0, 1))
            q = a + t * (b - a)                                     # nearest point on the curve
            d = float(np.linalg.norm(c - q))
            cos = float(np.dot(c, q) / (np.linalg.norm(c) * np.linalg.norm(q) + 1e-9))
            if cos < 0.96:                                          # wrong hue (e.g. dark green for gold)
                d = 1e9
            for m in range(3):                                      # keep the channel order of the base:
                for n in range(3):                                  # gold (255,190,40) has R > G >> B
                    gap = base[m] - base[n]
                    if (gap > 40 and c[m] < c[n]) or (gap > 100 and c[m] == c[n]):
                        d = 1e9                                     # so G = B (pinkish) is rejected
            best = min(best, (d, i + t))
        return best                                                 # (distance, position 0..2)
    for limit in range(40, 200, 10):                                # widen until enough colors
        cand = sorted((pos, int(code)) for code, rgb in zip(VGA_CODES, VGA_RGB)
                      for d, pos in [along(rgb)] if d < limit and rgb.sum() > 0)
        if len(cand) >= 8:
            break
    codes = [c for _, c in cand]
    pal = [snap(background)[0]]
    for i in range(15):
        pal.append(codes[round(i * (len(codes) - 1) / 14)])
    return pal


def preview(path, idx, pal_codes):
    """Save what the screen will show, for a quick look without the simulator."""
    rgb = np.array([code_to_rgb(c) for c in pal_codes])[idx]
    Image.fromarray(rgb.astype(np.uint8)).resize((512, 512), Image.NEAREST).save(path)
    print(f"preview {path}")


# ---------------------------------------------------------------- main
def main():
    if len(sys.argv) < 3:
        print(__doc__); sys.exit(1)
    mode = sys.argv[1]
    if mode == "jupiter":
        Image.fromarray(jupiter().astype(np.uint8)).save(sys.argv[2]); return

    src, dst = sys.argv[2], sys.argv[3]
    numtri, tex, tris = read_model(src)

    if mode == "flat":
        assert tex is None, "flat needs a model without texture"
        rgb = [int(v) for v in sys.argv[4].split(",")]
        pal = shading_ramp(rgb)
        print("palette:", " ".join(f"{c:02x}" for c in pal))
        write_model(dst, numtri, tris, pal=pal)

    elif mode in ("tex", "fixed"):
        assert tex is not None, "tex/fixed need a textured model (its UVs are reused)"
        img = load_image(sys.argv[4])
        if mode == "fixed":
            idx = fixed_rgb121(img)
            fixed_codes = [(i >> 3 & 1) * 0b110000 | (i >> 1 & 3) << 2 | (i & 1) * 0b11 for i in range(16)]
            preview(dst.replace(".bin", "_preview.png"), idx, fixed_codes)
            write_model(dst, numtri, tris, tex=pack_texture(idx))
        else:
            codes = choose_palette(img)
            idx = dither(img, codes)
            pal = [0] + codes                  # index 0 = black background
            print("palette:", " ".join(f"{c:02x}" for c in pal))
            preview(dst.replace(".bin", "_preview.png"), idx, pal)
            write_model(dst, numtri, tris, tex=pack_texture(idx), pal=pal)
    else:
        print(__doc__); sys.exit(1)


if __name__ == "__main__":
    main()
