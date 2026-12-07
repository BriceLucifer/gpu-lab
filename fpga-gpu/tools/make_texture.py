# /// script
# requires-python = ">=3.11"
# dependencies = ["pillow", "numpy"]
# ///
"""make_texture.py <image> <out.bin>: 256x256 texture with a 256-colour RGB565 palette for gpu.v.

Output: 256 x uint16 palette (little endian RGB565), then 65536 bytes of indices, row 0 = top.
Palette: k-means in RGB on a sample of the image (16 rounds), seeded from evenly spaced pixels.
"""
import sys
import numpy as np
from PIL import Image

src, dst = sys.argv[1], sys.argv[2]
img = np.asarray(Image.open(src).convert("RGB").resize((256, 256), Image.LANCZOS), dtype=np.float32)
px = img.reshape(-1, 3)
rng = np.random.default_rng(3)
sample = px[rng.choice(len(px), 20000, replace=False)]
centers = sample[np.linspace(0, len(sample) - 1, 256).astype(int)].copy()
for _ in range(16):
    d = ((sample[:, None, :] - centers[None]) ** 2).sum(-1)
    lab = d.argmin(1)
    for k in range(256):
        m = lab == k
        if m.any():
            centers[k] = sample[m].mean(0)
idx = np.empty(len(px), dtype=np.uint8)
for i in range(0, len(px), 8192):
    idx[i:i + 8192] = ((px[i:i + 8192, None, :] - centers[None]) ** 2).sum(-1).argmin(1)
c = np.clip(centers, 0, 255).astype(np.uint32)
pal = ((c[:, 0] >> 3) << 11) | ((c[:, 1] >> 2) << 5) | (c[:, 2] >> 3)
with open(dst, "wb") as f:
    f.write(pal.astype("<u2").tobytes())
    f.write(idx.tobytes())
err = np.sqrt(((px - centers[idx]) ** 2).sum(-1)).mean()
print(f"wrote {dst}: 256-colour palette, mean colour error {err:.1f} (0-255 scale)")
